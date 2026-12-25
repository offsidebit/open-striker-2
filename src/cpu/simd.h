// The SSE2 intrinsics: the processor's own on x86-64, elsewhere (ARM) SIMDe's versions of them (https://github.com/simd-everywhere/simde).
#pragma once
#if defined(__x86_64__)
#include <emmintrin.h>
#else
#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/x86/sse2.h>
#endif
