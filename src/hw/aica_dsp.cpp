// The effects processor, a block of samples at a time.
//
// The microprogram is written as 128 steps that run for one sample, then again for the next. The effects the game uses
// are reverbs: nearly every step combines values from the same sample, or from delay lines in sound RAM hundreds of
// samples old. So the program is turned inside out: each step runs for the whole block before the next step does, which
// is a plain loop over arrays. Only the steps that depend on their own result of a few samples ago (the one-pole
// filters inside the reverb) still run sample by sample, as a group.
//
// compile() works out where every operand comes from (which step wrote it, how many samples ago), orders the steps, and
// finds those groups. Between blocks the processor's memories (TEMP, MEMS) hold exactly what a step by step run leaves,
// so a program can change at any block boundary, and programs the block form does not cover (addresses computed by the
// program, delays shorter than a block) run in the step by step interpreter below: the output is bit-identical.
#include "aica_dsp.h"
#include <algorithm>
#include <cstring>
#include <type_traits>
#include <vector>

// Compiled twice, the faster version chosen when the program starts, where the system can do that.
#if defined(__linux__) && defined(__x86_64__)
#define VS2_VECTORIZE __attribute__((target_clones("avx2", "default")))
#else
#define VS2_VECTORIZE
#endif

namespace vs2::dsp {
namespace {

// ---- the processor's memories -------------------------------------------------------------------------------------
int32_t g_temp[128];   // TEMP: a ring that moves one place every sample
int32_t g_mems[32];    // MEMS: what steps read from sound RAM
uint32_t g_position = 0;   // decremented every sample: where TEMP and the delay lines are

// ---- decoding -----------------------------------------------------------------------------------------------------
struct Step {
    uint8_t TRA, TWT, TWA, XSEL, YSEL, IRA, IWT, IWA, TABLE, MWT, MRD, EWT, EWA;
    uint8_t ADRL, FRCL, SHIFT, YRL, NEGB, ZERO, BSEL, NOFL, ADREB, NXADR;
    int32_t coefficient;
    uint32_t address;   // the address offset register the step uses
};

constexpr int kSteps = 128;
Step g_steps[kSteps];   // the steps that are not empty
int g_stepCount = 0;
uint32_t g_ringWords = 0, g_ringBase = 0;   // the delay memory: its length and where it starts, in 16-bit words

uint16_t reg16(const uint8_t* registers, uint32_t offset) {
    uint16_t value;
    std::memcpy(&value, registers + offset, 2);
    return value;
}

void decode(const uint8_t* registers) {
    g_stepCount = 0;
    for (uint32_t step = 0; step < kSteps; ++step) {
        const uint32_t base = 0x3400 + step * 16;
        const uint16_t i0 = reg16(registers, base), i1 = reg16(registers, base + 4), i2 = reg16(registers, base + 8),
                       i3 = reg16(registers, base + 12);
        if (!(i0 | i1 | i2 | i3)) continue;
        Step& s = g_steps[g_stepCount++];
        s.TRA = (i0 >> 9) & 0x7F;
        s.TWT = (i0 >> 8) & 1;
        s.TWA = (i0 >> 1) & 0x7F;
        s.XSEL = (i1 >> 15) & 1;
        s.YSEL = (i1 >> 13) & 3;
        s.IRA = (i1 >> 7) & 0x3F;
        s.IWT = (i1 >> 6) & 1;
        s.IWA = (i1 >> 1) & 0x1F;
        s.TABLE = (i2 >> 15) & 1;
        s.MWT = (i2 >> 14) & 1;
        s.MRD = (i2 >> 13) & 1;
        s.EWT = (i2 >> 12) & 1;
        s.EWA = (i2 >> 8) & 0xF;
        s.ADRL = (i2 >> 7) & 1;
        s.FRCL = (i2 >> 6) & 1;
        s.SHIFT = (i2 >> 4) & 3;
        s.YRL = (i2 >> 3) & 1;
        s.NEGB = (i2 >> 2) & 1;
        s.ZERO = (i2 >> 1) & 1;
        s.BSEL = i2 & 1;
        s.NOFL = (i3 >> 15) & 1;
        s.ADREB = (i3 >> 8) & 1;
        s.NXADR = (i3 >> 7) & 1;
        s.coefficient = (int16_t)reg16(registers, 0x3000 + step * 4) >> 3;
        s.address = reg16(registers, 0x3200 + ((i3 >> 9) & 0x1Fu) * 4);
    }
    const uint32_t rbr = reg16(registers, 0x2804);
    g_ringWords = 8192u << ((rbr >> 13) & 3);
    g_ringBase = (rbr & 0xFFF) << 10;
}

// ---- arithmetic ---------------------------------------------------------------------------------------------------
int32_t sign24(int32_t v) { return (int32_t)((uint32_t)v << 8) >> 8; }
int32_t sign13(int32_t v) { return (int32_t)((uint32_t)v << 19) >> 19; }

// (x * y) >> 12 of a 24-bit and a 13-bit number, in 32-bit arithmetic: the low 12 bits of x apart from the rest.
inline int32_t multiply(int32_t x, int32_t y) { return (x >> 12) * y + (((x & 0xFFF) * y) >> 12); }

inline int32_t shifted(int32_t accumulator, int shift) {
    switch (shift) {
        case 0: return std::max(std::min(accumulator, 0x7FFFFF), -0x800000);
        case 1: return std::max(std::min((int32_t)((uint32_t)accumulator * 2), 0x7FFFFF), -0x800000);
        case 2: return sign24((int32_t)((uint32_t)accumulator * 2));
        default: return sign24(accumulator);
    }
}

// The 16-bit floating point format of the delay memory. (Written without branches so that loops over it vectorize.)
inline uint32_t pack(int32_t value) {
    const uint32_t sign = ((uint32_t)value >> 23) & 1;
    const int32_t magnitude = (value ^ (int32_t)((uint32_t)value << 1)) & 0xFFFFFF;
    // Leading zeros of the 24-bit magnitude, capped at 12: 23 less its base 2 exponent, which a float holds.
    const float asFloat = (float)magnitude;
    uint32_t floatBits;
    std::memcpy(&floatBits, &asFloat, sizeof floatBits);
    const int32_t exponent = std::min(12, 150 - (int32_t)(floatBits >> 23));
    // Below the cap the mantissa follows the leading digit; at the cap (a shift of 11) it is taken as it is.
    const uint32_t mantissa = ((uint32_t)value << std::min(exponent, 11)) >> 11;
    return (mantissa & 0x7FF) | sign << 15 | (uint32_t)exponent << 11;
}

inline int32_t unpack(uint16_t value) {
    const uint32_t sign = (value >> 15) & 1;
    const uint32_t stored = (value >> 11) & 0xF, exponent = std::min(stored, 11u);
    uint32_t bits = (uint32_t)(value & 0x7FF) << 11;
    bits |= (stored > 11 ? sign : sign ^ 1) << 22;
    bits |= sign << 23;
    return sign24((int32_t)bits) >> exponent;
}

inline uint32_t ring_byte(uint32_t word) { return ((g_ringBase + word) * 2) & 0x1FFFFE; }

// ---- one sample at a time -----------------------------------------------------------------------------------------
void run_sample(uint8_t* soundRam, const int32_t* sends, int32_t (*effects)[kBlock], int at) {
    int32_t accumulator = 0, memory = 0, fraction = 0, yRegister = 0;
    uint32_t addressRegister = 0;
    for (int k = 0; k < g_stepCount; ++k) {
        const Step& s = g_steps[k];
        const int32_t temp = g_temp[(s.TRA + g_position) & 0x7F];
        if (s.IWT) g_mems[s.IWA] = memory;
        const int32_t input = s.IRA < 32 ? g_mems[s.IRA] : s.IRA < 48 ? sign24(sends[s.IRA - 32] * 16) : 0;
        int32_t b = s.ZERO ? 0 : s.BSEL ? accumulator : temp;
        if (s.NEGB) b = -b;
        const int32_t x = s.XSEL ? input : temp;
        const int32_t y = s.YSEL == 0 ? fraction : s.YSEL == 1 ? s.coefficient : s.YSEL == 2 ? (yRegister >> 11) & 0x1FFF
                                                                                              : (yRegister >> 4) & 0xFFF;
        if (s.YRL) yRegister = input;
        const int32_t out = shifted(accumulator, s.SHIFT);
        accumulator = multiply(x, sign13(y)) + b;
        if (s.TWT) g_temp[(s.TWA + g_position) & 0x7F] = out;
        if (s.FRCL) fraction = s.SHIFT == 3 ? out & 0xFFF : (out >> 11) & 0x1FFF;
        if (s.MRD | s.MWT) {
            uint32_t word = s.address + s.NXADR;
            if (!s.TABLE) word += g_position;
            if (s.ADREB) word += addressRegister & 0xFFF;
            uint8_t* const place = soundRam + ring_byte(word & (s.TABLE ? 0xFFFFu : g_ringWords - 1));
            uint16_t value;
            if (s.MRD) {
                std::memcpy(&value, place, 2);
                memory = s.NOFL ? (int32_t)(int16_t)value * 256 : unpack(value);
            }
            if (s.MWT) {
                value = (uint16_t)(s.NOFL ? (uint32_t)(out >> 8) : pack(out));
                std::memcpy(place, &value, 2);
            }
        }
        if (s.ADRL) addressRegister = s.SHIFT == 3 ? (uint32_t)(out >> 12) & 0xFFF : (uint32_t)(input >> 16);
        if (s.EWT) effects[s.EWA][at] += out >> 8;
    }
    --g_position;
}

// ---- a block at a time --------------------------------------------------------------------------------------------

// The values a step produces over a block. The entries before the first sample are those of the previous samples.
constexpr int kHistory = 128;
struct alignas(32) Series {
    int32_t history[kHistory];
    int32_t now[kBlock];
};
Series g_out[kSteps];                      // each step's shifter output (the accumulator before the step)
alignas(32) int32_t g_accumulator[kSteps][kBlock];
Series g_read[kSteps];                     // what each step read from sound RAM
alignas(32) int32_t g_sends[16][kBlock];
Series g_inputs[kSteps];                   // the few inputs that are last sample's
alignas(32) const int32_t kZero[kBlock] = {};

// Two operations per step: its shifter output, and its accumulator.
struct Operation {
    int step;
    bool accumulator;
};
struct Group {
    std::vector<Operation> operations;   // more than one: they depend on each other's past, and run sample by sample
    bool onePole = false;                // ... in the one form all the game's effects use: see run_one_pole
};

struct Operands {
    const int32_t* x = nullptr;
    const int32_t* b = nullptr;                   // null: zero
    const int32_t* y = nullptr;                   // null: the coefficient
    int yKind = 1;                                // YSEL
    int fractionShift = 0;                        // YSEL 0: the shift mode of the step that loaded the fraction
};
Operands g_operands[kSteps];
std::vector<Group> g_groups;
struct TempHistory { int step, distance; };       // the step's output is used up to this many samples later
std::vector<TempHistory> g_histories;
struct LateInput { int step, reader; uint8_t place; };   // a MEMS place read before this sample's write of it
std::vector<LateInput> g_lateInputs;
struct Held { int reader; uint8_t place; };       // an input nothing in the program writes: a constant
std::vector<Held> g_held;
struct Loaded { uint8_t place; int step; };       // what MEMS holds after a sample
std::vector<Loaded> g_loaded;
std::vector<int> g_tempOrder;                     // the steps that write TEMP, in the order to store a block's values
bool g_tempInOrder = false;                       // ... a step at a time (otherwise a sample at a time)
bool g_blocks = false;                            // the program can run a block at a time
int g_blockLimit = kBlock;

// Strongly connected components (Tarjan), which come out in dependency order.
class Components {
public:
    Components(const std::vector<std::vector<int>>& uses, std::vector<std::vector<int>>& out) : uses_(uses), out_(out) {
        index_.assign(uses.size(), 0);
        low_.assign(uses.size(), 0);
        open_.assign(uses.size(), false);
    }
    void visit(int node) {
        index_[node] = low_[node] = ++count_;
        stack_.push_back(node);
        open_[node] = true;
        for (const int next : uses_[node]) {
            if (!index_[next]) {
                visit(next);
                low_[node] = std::min(low_[node], low_[next]);
            } else if (open_[next]) {
                low_[node] = std::min(low_[node], index_[next]);
            }
        }
        if (low_[node] != index_[node]) return;
        std::vector<int> component;
        int member;
        do {
            member = stack_.back();
            stack_.pop_back();
            open_[member] = false;
            component.push_back(member);
        } while (member != node);
        std::sort(component.begin(), component.end());
        out_.push_back(component);
    }
    bool visited(int node) const { return index_[node] != 0; }

private:
    const std::vector<std::vector<int>>& uses_;
    std::vector<std::vector<int>>& out_;
    std::vector<int> index_, low_, stack_;
    std::vector<bool> open_;
    int count_ = 0;
};

// Whether the delay memory lets a block's reads all come before its writes, and how long a block may be.
bool memory_allows_blocks() {
    const auto place = [](const Step& s) { return s.address + s.NXADR; };
    g_blockLimit = kBlock;
    for (int k = 0; k < g_stepCount; ++k) {
        const Step& s = g_steps[k];
        if (!(s.MRD | s.MWT)) continue;
        if (s.TABLE || s.ADREB) return false;
        for (int w = 0; w < g_stepCount; ++w) {
            if (!g_steps[w].MWT) continue;
            // The value at the place a step reads was written this many samples ago.
            const uint32_t distance = (place(s) - place(g_steps[w])) & (g_ringWords - 1);
            if (s.MRD && !(distance == 0 && w >= k)) g_blockLimit = (int)std::min<uint32_t>(g_blockLimit, distance);
            if (s.MWT && w != k) g_blockLimit = (int)std::min<uint32_t>(g_blockLimit, distance);
        }
    }
    return g_blockLimit >= 8;
}

// Whether a group is a one-pole filter: the accumulators of steps a..m-1 and the output of step m, where step a
// multiplies that output one sample ago (and may add an earlier accumulator), the others add independent products, and
// nothing else needs the partial sums.
bool is_one_pole(const Group& group, const Components& order) {
    const std::vector<Operation>& operations = group.operations;
    if (operations.size() < 2 || operations.back().accumulator) return false;
    const int output = operations.back().step, first = operations.front().step;
    if (output - first != (int)operations.size() - 1) return false;
    const auto from_group = [&](const int32_t* values) {
        for (int k = first + 1; k <= output; ++k)
            if (values >= g_out[k].history && values < g_out[k].now + kBlock) return true;
        return false;
    };
    for (int k = first; k < output; ++k) {
        const Operands& o = g_operands[k];
        if (!operations[(size_t)(k - first)].accumulator || o.yKind != 1 || g_steps[k].NEGB) return false;
        if (k > first && order.visited(2 * k)) return false;   // its shifter output, of a partial sum, is used
        if (k == first ? o.x != g_out[output].now - 1 : from_group(o.x) || o.b != g_accumulator[k - 1]) return false;
    }
    return true;
}

void order_temp_writes() {
    g_tempOrder.clear();
    for (int k = 0; k < g_stepCount; ++k)
        if (g_steps[k].TWT) g_tempOrder.push_back(k);
    g_tempInOrder = false;
    for (const int lowest : g_tempOrder) {   // from which place on do they all lie within 64?
        const auto above = [lowest](int k) { return (g_steps[k].TWA - g_steps[lowest].TWA) & 0x7F; };
        if (!std::all_of(g_tempOrder.begin(), g_tempOrder.end(), [&](int k) { return above(k) < kBlock; })) continue;
        std::stable_sort(g_tempOrder.begin(), g_tempOrder.end(), [&](int a, int b) { return above(a) < above(b); });
        g_tempInOrder = true;
        return;
    }
}

void compile() {
    g_groups.clear();
    g_histories.clear();
    g_lateInputs.clear();
    g_held.clear();
    g_loaded.clear();
    g_blocks = memory_allows_blocks();
    if (!g_blocks) return;

    // Node 2k is step k's shifter output, node 2k + 1 its accumulator.
    std::vector<std::vector<int>> uses(2 * (size_t)g_stepCount);
    int longest[kSteps] = {};   // per step, how many samples back its output is read

    int memory = -1, fraction = -1;                   // the last step that read sound RAM / loaded the fraction
    const int32_t* yRegister = kZero;
    int written[32];                                  // MEMS place -> the step whose sound RAM read it holds
    bool isWritten[32] = {};
    int final[32];                                    // the same at the end of a sample
    bool isFinal[32] = {};
    for (int k = 0, last = -1; k < g_stepCount; ++k) {
        if (g_steps[k].IWT) {
            final[g_steps[k].IWA] = last;
            isFinal[g_steps[k].IWA] = true;
        }
        if (g_steps[k].MRD) last = k;
    }
    const auto readings = [](int step) { return step < 0 ? kZero : g_read[step].now; };

    for (int k = 0; k < g_stepCount; ++k) {
        const Step& s = g_steps[k];
        Operands& o = g_operands[k];
        o = Operands{};
        const int output = 2 * k, accumulator = 2 * k + 1;
        if (k > 0) uses[output].push_back(accumulator - 2);

        if (s.IWT) {
            written[s.IWA] = memory;
            isWritten[s.IWA] = true;
        }
        const bool usesInput = s.XSEL || s.YRL;
        const int32_t* input = kZero;
        if (s.IRA >= 32) {
            if (s.IRA < 48) input = g_sends[s.IRA - 32];
        } else if (isWritten[s.IRA]) {
            input = readings(written[s.IRA]);
        } else if (usesInput) {
            input = g_inputs[k].now;
            if (isFinal[s.IRA])
                g_lateInputs.push_back({final[s.IRA], k, s.IRA});
            else
                g_held.push_back({k, s.IRA});
        }

        // The place TRA names was last written by the nearest step before this one, in this sample or an earlier one.
        const bool usesTemp = !s.XSEL || (!s.BSEL && !s.ZERO);
        const int32_t* temp = kZero;
        if (usesTemp) {
            int writer = -1, distance = 0;
            for (; distance <= 128 && writer < 0; ++distance)
                for (int w = (distance ? g_stepCount : k) - 1; w >= 0; --w)
                    if (g_steps[w].TWT && ((s.TRA - distance) & 0x7F) == g_steps[w].TWA) {
                        writer = w;
                        break;
                    }
            if (writer < 0) {   // nothing writes TEMP at all
                g_blocks = false;
                return;
            }
            --distance;
            temp = g_out[writer].now - distance;
            longest[writer] = std::max(longest[writer], distance);
            if (distance < kBlock) uses[accumulator].push_back(2 * writer);
        }

        o.x = s.XSEL ? input : temp;
        if (!s.ZERO) {
            if (!s.BSEL) {
                o.b = temp;
            } else if (k > 0) {
                o.b = g_accumulator[k - 1];
                uses[accumulator].push_back(accumulator - 2);
            }
        }
        o.yKind = s.YSEL;
        if (s.YSEL == 0) {
            o.y = fraction < 0 ? kZero : g_out[fraction].now;
            if (fraction >= 0) {
                o.fractionShift = g_steps[fraction].SHIFT;
                uses[accumulator].push_back(2 * fraction);
            }
        } else if (s.YSEL >= 2) {
            o.y = yRegister;
        }

        if (s.YRL) yRegister = input;
        if (s.FRCL) fraction = k;
        if (s.MRD) memory = k;
    }
    for (int k = 0; k < g_stepCount; ++k)
        if (longest[k]) g_histories.push_back({k, longest[k]});
    for (int i = 0; i < 32; ++i)
        if (isFinal[i]) g_loaded.push_back({(uint8_t)i, final[i]});

    order_temp_writes();

    // Only what reaches TEMP, sound RAM or an effect output has to be computed.
    std::vector<std::vector<int>> components;
    Components order(uses, components);
    for (int k = 0; k < g_stepCount; ++k)
        if ((g_steps[k].TWT | g_steps[k].MWT | g_steps[k].EWT) && !order.visited(2 * k)) order.visit(2 * k);
    for (const std::vector<int>& component : components) {
        Group group;
        for (const int node : component) group.operations.push_back({node / 2, (node & 1) != 0});
        g_groups.push_back(group);
    }
    for (Group& group : g_groups) group.onePole = is_one_pole(group, order);
}

// The operations over `count` samples from `from`. In a group they are called for one sample at a time.
inline __attribute__((always_inline)) void shift_loop(int32_t* out, const int32_t* accumulator, int shift, int from,
                                                      int to) {
    switch (shift) {
        case 0: for (int i = from; i < to; ++i) out[i] = shifted(accumulator[i], 0); break;
        case 1: for (int i = from; i < to; ++i) out[i] = shifted(accumulator[i], 1); break;
        case 2: for (int i = from; i < to; ++i) out[i] = shifted(accumulator[i], 2); break;
        default: for (int i = from; i < to; ++i) out[i] = shifted(accumulator[i], 3); break;
    }
}

VS2_VECTORIZE void shift_block(int32_t* __restrict out, const int32_t* __restrict accumulator, int shift, int count) {
    shift_loop(out, accumulator, shift, 0, count);
}

inline int32_t y_operand(const Operands& o, int i) {
    switch (o.yKind) {
        case 0: return o.fractionShift == 3 ? o.y[i] & 0xFFF : (o.y[i] >> 11) & 0x1FFF;
        case 2: return (o.y[i] >> 11) & 0x1FFF;
        default: return (o.y[i] >> 4) & 0xFFF;
    }
}

VS2_VECTORIZE void multiply_block(int32_t* __restrict out, const int32_t* __restrict x, int32_t y, int count) {
    for (int i = 0; i < count; ++i) out[i] = multiply(x[i], y);
}
VS2_VECTORIZE void multiply_add_block(int32_t* __restrict out, const int32_t* __restrict x, int32_t y,
                                      const int32_t* __restrict b, int count) {
    for (int i = 0; i < count; ++i) out[i] = multiply(x[i], y) + b[i];
}

void accumulate(int k, int from, int to) {
    const Step& s = g_steps[k];
    const Operands& o = g_operands[k];
    int32_t* const out = g_accumulator[k];
    for (int i = from; i < to; ++i) {
        const int32_t b = o.b ? (s.NEGB ? -o.b[i] : o.b[i]) : 0;
        out[i] = multiply(o.x[i], sign13(o.yKind == 1 ? s.coefficient : y_operand(o, i))) + b;
    }
}

void run_operation(const Operation& operation, int count) {
    const int k = operation.step;
    if (!operation.accumulator) {
        shift_block(g_out[k].now, k ? g_accumulator[k - 1] : kZero, g_steps[k].SHIFT, count);
        return;
    }
    const Operands& o = g_operands[k];
    if (o.yKind == 1 && !o.b)
        multiply_block(g_accumulator[k], o.x, sign13(g_steps[k].coefficient), count);
    else if (o.yKind == 1 && !g_steps[k].NEGB)
        multiply_add_block(g_accumulator[k], o.x, sign13(g_steps[k].coefficient), o.b, count);
    else
        accumulate(k, 0, count);
}

// out[n] = shifted(out[n - 1] * c + sum of the other steps' products): the sum is a plain loop, the rest a short one.
void run_one_pole(const Group& group, int count) {
    const int first = group.operations.front().step, output = group.operations.back().step;
    const int32_t* const start = g_operands[first].b ? g_operands[first].b : kZero;
    for (int k = first + 1; k < output; ++k)
        multiply_add_block(g_accumulator[k], g_operands[k].x, sign13(g_steps[k].coefficient),
                           k == first + 1 ? start : g_accumulator[k - 1], count);
    const int32_t* const rest = output - first > 1 ? g_accumulator[output - 1] : start;
    const int32_t y = sign13(g_steps[first].coefficient);
    int32_t* const out = g_out[output].now;
    int32_t* const total = g_accumulator[output - 1];   // (which the next step may add to)
    int32_t last = out[-1];
    const auto run = [&](auto shift) {
        for (int i = 0; i < count; ++i) {
            total[i] = multiply(last, y) + rest[i];
            out[i] = last = shifted(total[i], decltype(shift)::value);
        }
    };
    switch (g_steps[output].SHIFT) {
        case 0: run(std::integral_constant<int, 0>{}); break;
        case 1: run(std::integral_constant<int, 1>{}); break;
        case 2: run(std::integral_constant<int, 2>{}); break;
        default: run(std::integral_constant<int, 3>{}); break;
    }
}

void run_group(const Group& group, int count) {
    for (int i = 0; i < count; ++i)
        for (const Operation& operation : group.operations) {
            const int k = operation.step;
            if (operation.accumulator)
                accumulate(k, i, i + 1);
            else
                g_out[k].now[i] = shifted(k ? g_accumulator[k - 1][i] : 0, g_steps[k].SHIFT);
        }
}

// A step's delay line over the block: its place moves back one word every sample, around the ring. `piece` gets the
// lowest of a run of consecutive words, the last sample of the run (whose word that is), and the length.
template <typename Piece>
void along_ring(const Step& s, uint8_t* soundRam, int count, Piece piece) {
    uint32_t place = (s.address + s.NXADR + g_position) & (g_ringWords - 1);
    for (int done = 0; done < count;) {
        const int length = (int)std::min<uint32_t>((uint32_t)(count - done), place + 1);   // down to the ring's start
        const uint32_t lowest = place - (uint32_t)(length - 1);
        if (((g_ringBase + place) & 0xFFFFF) >= (uint32_t)length) {
            piece(soundRam + ring_byte(lowest), done + length - 1, length);
        } else {   // around the end of sound RAM
            for (int i = 0; i < length; ++i) piece(soundRam + ring_byte(place - (uint32_t)i), done + i, 1);
        }
        done += length;
        place = (lowest - 1) & (g_ringWords - 1);
    }
}

VS2_VECTORIZE void unpack_run(int32_t* __restrict last, const uint8_t* __restrict words, int length, bool raw) {
    uint16_t values[kBlock];
    std::memcpy(values, words, 2 * (size_t)length);
    int32_t* const first = last - (length - 1);
    if (raw)
        for (int i = 0; i < length; ++i) first[i] = (int32_t)(int16_t)values[length - 1 - i] * 256;
    else
        for (int i = 0; i < length; ++i) first[i] = unpack(values[length - 1 - i]);
}

VS2_VECTORIZE void pack_run(uint8_t* __restrict words, const int32_t* __restrict last, int length, bool raw) {
    uint16_t values[kBlock];
    const int32_t* const first = last - (length - 1);
    if (raw)
        for (int i = 0; i < length; ++i) values[length - 1 - i] = (uint16_t)(first[i] >> 8);
    else
        for (int i = 0; i < length; ++i) values[length - 1 - i] = (uint16_t)pack(first[i]);
    std::memcpy(words, values, 2 * (size_t)length);
}

// TEMP as the samples left it. A place may be written by one step now and by another one later; when the places the
// steps write lie within 64 of each other, the step with the higher one is always the later, so g_tempOrder does.
void store_temp(int count) {
    if (g_tempInOrder) {
        for (const int k : g_tempOrder) {
            const uint32_t first = g_steps[k].TWA + g_position;
            const int32_t* const out = g_out[k].now;
            for (int i = 0; i < count;) {
                const uint32_t place = (first - (uint32_t)i) & 0x7F;
                const int length = std::min(count - i, (int)place + 1);
                for (int j = 0; j < length; ++j) g_temp[place - (uint32_t)j] = out[i + j];
                i += length;
            }
        }
        return;
    }
    for (int i = 0; i < count; ++i)
        for (const int k : g_tempOrder) g_temp[(g_steps[k].TWA + g_position - (uint32_t)i) & 0x7F] = g_out[k].now[i];
}

void run_blocks(uint8_t* soundRam, const int32_t (*sends)[16], int count, int32_t (*effects)[kBlock]) {
    for (int i = 0; i < count; ++i)
        for (int send = 0; send < 16; ++send) g_sends[send][i] = sign24(sends[i][send] * 16);
    for (int k = 0; k < g_stepCount; ++k) {
        const Step& s = g_steps[k];
        if (!s.MRD) continue;
        int32_t* const out = g_read[k].now;
        along_ring(s, soundRam, count, [out, raw = s.NOFL != 0](const uint8_t* words, int last, int length) {
            unpack_run(out + last, words, length, raw);
        });
    }
    for (const TempHistory& h : g_histories)
        for (int back = 1; back <= h.distance; ++back)
            g_out[h.step].history[kHistory - back] = g_temp[(g_steps[h.step].TWA + g_position + (uint32_t)back) & 0x7F];
    for (const LateInput& late : g_lateInputs) {
        int32_t* const to = g_inputs[late.reader].now;
        to[0] = g_mems[late.place];
        std::memcpy(to + 1, late.step < 0 ? kZero : g_read[late.step].now, sizeof(int32_t) * (size_t)(count - 1));
    }
    for (const Held& held : g_held) std::fill_n(g_inputs[held.reader].now, count, g_mems[held.place]);

    for (const Group& group : g_groups) {
        if (group.operations.size() == 1)
            run_operation(group.operations[0], count);
        else if (group.onePole)
            run_one_pole(group, count);
        else
            run_group(group, count);
    }

    for (int k = 0; k < g_stepCount; ++k) {
        const Step& s = g_steps[k];
        const int32_t* const out = g_out[k].now;
        if (s.MWT)
            along_ring(s, soundRam, count, [out, raw = s.NOFL != 0](uint8_t* words, int last, int length) {
                pack_run(words, out + last, length, raw);
            });
        if (s.EWT)
            for (int i = 0; i < count; ++i) effects[s.EWA][i] += out[i] >> 8;
    }
    store_temp(count);
    for (const Loaded& loaded : g_loaded) g_mems[loaded.place] = loaded.step < 0 ? 0 : g_read[loaded.step].now[count - 1];
    g_position -= (uint32_t)count;
}

bool g_changed = true;

}  // namespace

void registers_changed() { g_changed = true; }

void run_block(const uint8_t* registers, uint8_t* soundRam, const int32_t (*sends)[16], int count,
               int32_t (*effects)[kBlock]) {
    if (g_changed) {
        decode(registers);
        compile();
        g_changed = false;
    }
    for (int effect = 0; effect < 16; ++effect) std::memset(effects[effect], 0, sizeof(int32_t) * (size_t)count);
    if (g_stepCount == 0) {
        g_position -= (uint32_t)count;
        return;
    }
    if (g_blocks && count <= g_blockLimit) {
        run_blocks(soundRam, sends, count, effects);
        return;
    }
    for (int i = 0; i < count; ++i) run_sample(soundRam, sends[i], effects, i);
}

}  // namespace vs2::dsp
