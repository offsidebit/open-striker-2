# 13. Model transform on the GPU (`--gpu-transform`)

Status: experimental, off by default. The first slice was written on 2026-12-14 under a deadline. Its
verification status is in "Status" below. Without the flag nothing changes: both gates are bit-identical.

## Why

The game still works like the Dreamcast. The CPU transforms, lights and projects every model vertex. It sends
screen-space vertices through the tile accelerator (TA) stream to the frame decoder, and the GL renderer only
rasterises them.

A profile of the main thread in a match found:
- about 20% in native model drawing: `ModelDrawer::draw_mesh`, the per-vertex XMTRX transform, matrices and poses;
- about 14% in TA decode and frame building;
- about 12% in GL submission, including a ~750 KB vertex copy per frame;
- about 700 draws and about 19k vertices per frame.

The goal: upload static meshes to the GPU once, then send per draw only a matrix and the lighting state, and let
the vertex shader do the transform.

## How models reach the screen (CPU path)

`src/game/gfx/model_drawer.cpp`, entries 0C037720 (default) and 0C037722 (faded).

### Data layout in guest RAM

- **Model:** a 24-byte header, then meshes.
- **Mesh:**
  - +0 PCW, +4 ISP/TSP, +8 TSP, +12 texture word;
  - +16 bounding sphere;
  - +36 texture id (signed byte);
  - +40 ambient;
  - +44 face colour, +60 face offset colour;
  - +76 body size, +80 body.
- **Body:** blocks. Each block is a flags word, then a count, then vertex records.
  - Flags: triangles 0x08, clipped strip 0x10, gouraud 0x40, continues 0x80.
- **Vertex record:** 32 bytes `{x, y, z, n0, n1, n2, u, v}`, or an 8-byte reference to a shared record.
  The only attributes are position, normal and uv.

### Pose

- Models are rigid; there is no skinning.
- Each part is drawn with whatever XMTRX the caller set. model_part_matrix.cpp and the player pose code push
  and pop matrices per segment, so a player is many small rigid draws, each with its own matrix.

### Transform

- The XMTRX rows are: row 0 = w, rows 1 and 2 = screen x and y before the divide, row 3 = view depth.
- The CPU computes `x = r1·p / r0·p`, `y = r2·p / r0·p` and `invW = 1 / r0·p`.
- Projection, viewport and widescreen are already folded into XMTRX by the game.
- The renderer's vertex shader then maps (x, y, 1/w) to NDC (uScale, uXOff), and its fragment shader writes log
  depth from 1/w.

### Lighting (per vertex)

- `intensity = light.w + max(0, dot(light.xyz, (n1, n2, n0)))`, where light.w is the mesh ambient.
- Constant meshes use intensity 1.
- Highlight meshes (texture id > 0) add an offset intensity, looked up in a guest table:
  `index = trunc(dot(n', highlight))`, used when it is above 309.
- The TA header uses the intensity colour type. The decoder (`ta_decoder.cpp`, `decode_vertex`) multiplies the
  face and offset colours by the intensities and quantises them to bytes.
- A fade below 1 moves the mesh to the translucent list.
- Texture ids -2 and -3 go to sub-drawers (vertex-colour meshes).

### Culling and clipping (CPU)

- **Per mesh:** a bounding-sphere test against the near limit and the four screen edges (in widescreen, the
  widened edges). The result is culled, inside, or crossing the near plane.
- **Crossing blocks:** they go through a near-plane clipper that creates vertices.
- **Back faces:** culled in `render::FrameBuilder::emit_strip`, by the sign of the screen-space area, with the
  strip's alternating winding.
- **Flat blocks** (non-gouraud): each triangle takes its last vertex's colours.

### Output

- **FIFO lists** (`fifo_`): headers and vertices go as values through `ta_native_*_direct` (src/hw/ta.cpp), then
  `ta_stream_native_*` into `ContextDecoder` (src/platform/ta_decoder.cpp), then `FrameBuilder`, then
  `render::Frame`.
  - In direct mode ta.cpp only forwards vertices; it does not count them.
- **Lists built in RAM** (`ram_`): their parameters become runs that the DMA applies later.

### What the game can observe

- the list pointers (listWrite_/queue_ advance 32 bytes per vertex, stored back at 0C20F398 after each mesh);
- the header cache at 0C1BED80;
- the stack frame and registers;
- the last one or two transformed vertices, which the loop leaves in `highlight_` (fr8..fr11).

### Renderer

- A `Frame` holds screen-space vertices and `Draw`s (material, pass, vertex range).
- Passes are drawn in the order Opaque, PunchThrough, Translucent; draws keep their submission order within a pass.
- `sort_translucent` reorders translucent triangles on the CPU.

## Design (GPU path)

1. **Eligibility.** Decided per block in `ModelDrawer::emit_vertices_gpu`. A block takes the GPU path when all of
   these hold:
   - it is a FIFO list;
   - the sphere test says the block does not cross the near plane. This is the drawer's own test, so it uses the
     widened edges in widescreen and the 4:3 edges otherwise, exactly as the CPU path does;
   - texture id >= 0 with lit or constant shading;
   - the block is gouraud;
   - it uses 32-bit uv;
   - it is in the opaque or punch-through list.

   Everything else falls back to the CPU path, per block:
   - lists built in RAM (the DMA applies them later; a GPU draw would be out of order);
   - near-plane-crossing blocks;
   - highlight shading;
   - flat blocks;
   - 16-bit uv;
   - translucent and faded meshes (per-triangle CPU sort);
   - the -2/-3 sub-drawers;
   - sprites, shadows and modifier volumes.
2. **Game-state equivalence.** The GPU path walks the block's records once, without transforming them. It
   advances the cursor, listWrite_ and queue_ by exactly the bytes the CPU path would, and recomputes the
   `highlight_` leak from the last two vertices with the same SSE transform. So everything the game can observe
   should stay bit-identical, and guest RAM plus audio must match flag-off. `verify.sh` checks this.
3. **Mesh cache** (`src/render/gpu_models.{h,cpp}`):
   - Key: the block's guest address. A content hash of the gathered vertices and strip lengths decides whether the
     cached copy still holds; a different hash rebuilds it in place.
   - Value: a static VBO `{pos, normal (n1, n2, n0), u, v}` and an index buffer triangulated from the strips. Odd
     strip triangles get their first two vertices swapped, so the screen-area cull test needs no per-triangle flip.
   - GL buffers are created lazily when the mesh is first drawn.
4. **Frame data:**
   - `render::GpuDraw` = {mesh id, XMTRX (16 floats, column-major as `g_cpu.xf.f`), light vec4, lit flag, face and
     offset colours, uniform-face flag, cull mode}.
   - `Frame::gpuDraws` holds them, and `Draw::gpu` (-1 by default) indexes into it.
   - The block's TA header still goes through `ta_native_header_direct`, so material, pass and cull come from the
     decoder's own code.
   - The drawer then calls `ta_stream_native_gpu_draw` (ta_decoder.cpp). It fills in the decoder's face colours and
     calls `FrameBuilder::gpu_draw`, which closes the open strip and pushes a Draw at the current position, so order
     is kept.
   - `emit_strip` never appends vertices to a GPU draw.
5. **Renderer.** `draw_frame` sets the material state as for any draw (depth, blend, stencil, uniforms, texture,
   sampler), then calls `gpu_models_draw` instead of `glDrawArrays`. That function:
   - binds a program linked from its own vertex shader and the renderer's fragment shader object, taken from the
     current program, so texturing, fog, alpha test and log depth are the same code;
   - copies the renderer program's current uniforms into it;
   - sets the matrix and lighting uniforms, and the cull state (glCullFace, with the winding from the screen-area
     sign);
   - draws the mesh's VAO, then restores the program and VAO.
6. **Not changed:**
   - src/hw/ta.cpp (off-limits). Direct vertices were never counted there, so no change was needed.
   - Translucent sorting.
   - Shadow volumes.

## Verification

- **Default path:** `tools/gate.sh work/disc/vs2.cdi` and `--4x3` must print the OK line.
- **Flag on:** `verify.sh [binary]`. It runs the gate's session with the flag off
  and on, at the same time.
  - (a) Game state: `VS2_STATE_HASH=1` prints a guest-RAM hash (all 16 MB) for every rendered frame
    (`src/platform/state_hash.cpp`, one hook line in pvr_render.cpp). The lists must be identical, and so must the
    audio.
  - (b) Pictures: screenshots at `$SHOTS`. The script prints a table of the % of pixels differing by more than
    `$TOL` levels and the max error, and writes side-by-side images into .
- **Expected small differences:** the GPU path keeps colours in float (the decoder quantises intensity colours
  to bytes), and rasterisation of the same triangles may differ by rounding.
- **Coverage:** `VS2_GPU_STATS=1` prints the vertices drawn by the GPU path, and `VS2_TA_STATS=1` the vertices
  still sent as values.

## Status (end of the first session, 2026-12-14)

The first slice works and is verified.

### Default path (no flag)

Both gates are bit-identical (binary built from this tree):

- `tools/gate.sh work/disc/vs2.cdi`: "gate OK: 11829 frame hashes and audio identical"
- `--4x3`: "gate OK: 11829 frame hashes and audio identical"

### Flag on (verify.sh over the gate session, 12001 frames, `--widescreen`)

**Game state:** all 11829 per-frame guest-RAM hashes are identical to flag-off, and so is the audio.

**Pictures:**

| frame | scene | % pixels off by more than 8 levels | max error |
|---|---|---|---|
| 900 | attract stadium | 0.000 | 2 |
| 2200 | menu | 0.000 | 0 |
| 4850 | formation | 0.000 | 2 |
| 6500 | match, kickoff HUD | 0.000 | 42 (a few pixels) |
| 9500 | match wide | 0.000 | 9 |
| 12000 | close-up | 0.000 | 2 |

Side-by-side images: frame_*_cpu_vs_gpu.png.

**Coverage:**

- The GPU path takes about 7.9k vertices per frame: 94.9M over the run, in 3.79M blocks and 3957 distinct
  meshes (17 rebuilt in place).
- About 49.5M vertices are still sent as values (VS2_TA_STATS, flag on).
- So about 66% of all natively submitted vertices go through the GPU path. Some of the remaining third are not
  model vertices (VS2_TA_STATS counts all native vertices), so it is not all model fallback.
- The fallback breakdown by reason is not measured yet.

### Paired A/B (same binary, flag off and on at the same time; `--scale 1 --msaa 1 --widescreen`)

| run | off | on |
|---|---|---|
| no drawing, 12001 frames | 2.83 ms/frame wall, 3.78 ms CPU | 2.42 ms/frame wall (-14%), 3.41 ms CPU (-10%) |
| drawing (radeonsi), 7000 frames | 3.17 ms/frame wall, 4.70 ms CPU | 4.16 ms/frame wall (+31%), 5.86 ms CPU (+25%) |
| same, after copying uniforms only on material/pass change | 3.82 ms/frame wall, 5.48 ms CPU | 5.70 ms/frame wall (+49%), 7.04 ms CPU (+28%) |

The game, decoding and frame-building side is faster. Drawing is slower because of the slice's per-draw GL cost:
about 320 GPU draws per frame, each with a program switch, about 15 glGetUniform and glUniform calls
(`copy_uniforms`), and two glGetIntegerv. That cost has to go before the flag can pay off (next steps 3 and 6). Copying uniforms only on a material or pass
change did not help (the second drawing row was a noisier pair). The remaining suspects are the program switch per
draw and the many tiny glDrawElements calls: batch or instance them.

GPU time and bytes uploaded per frame were not measured yet.

## Open questions and next steps

1. **Verify:** run verify.sh. Then:
   - if the state differs, find what the game reads back. Suspects: the `highlight_` leak, the carry NaN case in
     lit blocks, and `clipWord_`.
   - if pictures differ beyond rounding, check the cull winding, the uniform-face colour and uv/perspective.
2. **Measure coverage** (GPU vertices / all model vertices) per scene. Then extend the GPU path:
   - highlight shading: upload the guest table rows as a uniform buffer;
   - flat blocks: a flat-varying variant of the program (the fragment shader takes vBase smooth);
   - 16-bit uv;
   - lists built in RAM: needs a native "GPU draw" kind in ta.cpp runs; ta.cpp is off-limits today;
   - near-plane-crossing meshes: GL clipping with a user clip plane on the depth row instead of the CPU clipper;
   - translucent: draw-level sorting is not the same as the CPU per-triangle sort, so this needs a decision.
3. **Per-draw cost.** `copy_uniforms` reads the renderer program's uniforms back with glGetUniform per GPU draw.
   Replace it with a uniform block shared by both programs, or with the renderer exporting its material uniform
   values. Batch consecutive GPU draws with the same material into one multi-draw with per-draw matrices (UBO or
   SSBO), or instance them.
4. **Mesh cache lifetime.** Meshes are never evicted and are keyed by block address only. Add an LRU or a frame
   stamp, and make a rebuild never touch a mesh referenced by the frame being drawn.
5. **Paired A/B:** `ab.sh [binary] [frames]` (set DRAW=1 to include GL). Still to
   add: GPU time, draw calls, bytes uploaded per frame.
6. **Cheaper per-frame CPU side.** The drawer still reads every record and `gpu_mesh_for` hashes every block every
   frame. Instead, key by address and check a cheap generation: the guest RAM page generations, as the texture
   cache does with g_vramPageGen, or a write watch on the model's pages. Then skip the walk entirely and only
   advance the pointers by a cached byte count, recomputing the highlight_ leak from the cached last two records.
