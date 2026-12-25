// VS2_CHECK_FUZZ=<file> (a development aid, with VS2_CHECK_REWRITES): checks the functions, and the branches of
// functions, that play does not reach. While the session runs, the values of every parameter are remembered under the
// parameter's name ("player", "record", ...). Every few frames some functions are called with such values, after a few
// bytes of the structures they point to have been changed to constants the original's own code mentions, and compared
// with their originals; then everything is put back.
//
// The file (tools/fuzz_signatures.py writes it) has one function per line: <address> <name> <source file> <parameter>...,
// where a parameter is c (the match context), u:<name> (an integer or address) or f:<name> (a float). A line starting with
// "-" only teaches parameter values: that function is not called.
//   VS2_FUZZ_ONLY=<name>,...   call only these
//   VS2_FUZZ_SEED=<n>, VS2_FUZZ_EVERY=<frames> (default 40), VS2_FUZZ_CALLS=<calls each time> (default 300)
// A summary per function is printed at exit. A call that hangs or crashes is abandoned.
#include "rewrite_trial.h"

#ifdef _WIN32   // it relies on signals
void vs2::game::fuzz_observe(const char*, bool) {}
#else
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "abi.h"

namespace vs2::game {
namespace {

// The last values seen of one parameter name.
struct Pool {
    static constexpr size_t kSize = 48;
    std::vector<uint32_t> values;
    size_t next = 0;
    void add(uint32_t value) {
        if (std::find(values.begin(), values.end(), value) != values.end()) return;
        if (values.size() < kSize) {
            values.push_back(value);
        } else {
            values[next++ % kSize] = value;
        }
    }
};

struct Parameter {
    char kind;       // 'c', 'u' or 'f'
    Pool* pools[3];  // of this parameter, of this name in the function's source file, and of this name anywhere
    void add(uint32_t value) const {
        for (Pool* pool : pools) pool->add(value);
    }
    // The closest pool that has values; now and then the next one.
    const Pool& values() const;
};

struct Function {
    uint32_t address = 0;
    std::string name;
    std::vector<Parameter> parameters;
    bool called = true;
    bool hasContext = false;
    std::vector<uint32_t> constants, offsets;   // that the original's code mentions
    uint32_t tried = 0, outcomes[5] = {}, usedDevices = 0;
};

long number_from(const char* name, long otherwise) {
    const char* v = std::getenv(name);
    return v ? std::atol(v) : otherwise;
}

uint32_t random_bits() {
    static uint32_t state = 2654435761u * static_cast<uint32_t>(number_from("VS2_FUZZ_SEED", 1));
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
uint32_t random_below(size_t n) { return static_cast<uint32_t>((uint64_t{random_bits()} * n) >> 32); }
template <typename T>
T any_of(const std::vector<T>& values) { return values[random_below(values.size())]; }

const Pool& Parameter::values() const {
    int at = 0;
    while (at < 2 && pools[at]->values.empty()) ++at;
    if (at < 2 && random_below(24) == 0) ++at;
    return *pools[at];
}

bool is_pointer(uint32_t value) { return value >= 0x0C000000u && value < 0x0D000000u; }
bool is_plain_float(uint32_t bits) {
    const uint32_t exponent = (bits >> 23) & 0xFF;
    return exponent > 0x60 && exponent < 0xA0;
}

class Fuzzer {
public:
    explicit Fuzzer(const char* path) {
        std::ifstream file(path);
        const std::string only = std::string(",") + (std::getenv("VS2_FUZZ_ONLY") ? std::getenv("VS2_FUZZ_ONLY") : "") + ",";
        for (std::string line; std::getline(file, line);) {
            std::istringstream words(line);
            Function f;
            std::string address, fileName, word;
            words >> address >> f.name >> fileName;
            if (address[0] == '-') f.called = false, address.erase(0, 1);
            if (only != ",," && only.find("," + f.name + ",") == std::string::npos) f.called = false;
            f.address = static_cast<uint32_t>(std::strtoul(address.c_str(), nullptr, 16));
            while (words >> word) {
                const std::string place = std::to_string(f.parameters.size());
                f.parameters.push_back({word[0], {&pools_[f.name + " " + place], &pools_[fileName + " " + word], &pools_[word]}});
                f.hasContext |= word[0] == 'c';
            }
            read_constants(f);
            functions_.push_back(std::move(f));
        }
        for (Function& f : functions_) {
            byName_[f.name] = &f;
            if (f.called) targets_.push_back(&f);
        }
        for (const int number : {SIGALRM, SIGSEGV, SIGFPE, SIGABRT})
            signal(number, [](int raised) {
                if (raised == SIGALRM && !pthread_equal(pthread_self(), caller_)) {   // any thread may get the alarm
                    pthread_kill(caller_, raised);
                    return;
                }
                if (!g_trialCall) _exit(9);
                abandon_trial(raised);
            });
    }

    void observe(const char* name, bool outermost) {
        Function*& f = byPointer_[name];
        if (!f) {
            const auto found = byName_.find(name);
            if (found == byName_.end()) return;
            f = found->second;
        }
        uint32_t integers = 0, floats = 0, stack = 0;
        for (const Parameter& p : f->parameters) {
            if (p.kind == 'c') continue;
            const bool isFloat = p.kind == 'f';
            const uint32_t slot = isFloat ? floats++ : integers++;
            const uint32_t value = slot < (isFloat ? 8 : 4) ? (isFloat ? g_cpu.fr.u[4 + slot] : g_cpu.r[4 + slot])
                                                            : load<uint32_t>(g_cpu.r[15] + 4 * stack++);
            p.add(value);
            (isFloat ? anyFloat_ : anyInteger_).add(value);
        }
        static const uint64_t every = static_cast<uint64_t>(number_from("VS2_FUZZ_EVERY", 40));
        if (!outermost || !f->hasContext || g_frames < nextFrame_ || targets_.empty()) return;
        nextFrame_ = g_frames + every;
        static const long calls = number_from("VS2_FUZZ_CALLS", 300);
        for (long i = 0; i < calls; ++i) call(*targets_[(at_++) % targets_.size()]);
    }

    void print_summary() const {
        for (const Function* f : targets_)
            if (f->tried)
                std::fprintf(stderr, "[fuzz]   %-40s %6u calls: %6u same %5u different %5u not comparable %5u original "
                             "stops %5u only the rewrite stops %5u beyond memory\n", f->name.c_str(), f->tried, f->outcomes[0],
                             f->outcomes[1], f->outcomes[2], f->outcomes[3], f->outcomes[4], f->usedDevices);
    }

private:
    // The immediates and displacements in the first kilobyte of the original's code.
    static void read_constants(Function& f) {
        const auto code = [](uint32_t at) { return load<uint16_t>(at); };
        for (uint32_t at = f.address; at < f.address + 1024; at += 2) {
            const uint32_t op = code(at);
            if ((op & 0xF000) == 0xE000 || (op & 0xFF00) == 0x8800) {
                f.constants.push_back(static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op & 0xFF))));
            } else if ((op & 0xF000) == 0x9000) {
                const auto value = static_cast<int16_t>(code(at + 4 + 2 * (op & 0xFF)));
                f.constants.push_back(static_cast<uint32_t>(static_cast<int32_t>(value)));
                if (value > 0) f.offsets.push_back(static_cast<uint32_t>(value));
            } else if ((op & 0xF000) == 0x5000) {
                f.offsets.push_back(4 * (op & 15));
            } else if ((op & 0xFF00) == 0x8400) {
                f.offsets.push_back(op & 15);
            } else if ((op & 0xFF00) == 0x8500) {
                f.offsets.push_back(2 * (op & 15));
            }
        }
        f.offsets.push_back(0);
        f.constants.push_back(0);
    }

    static uint32_t small_integer(const Function& f) {
        const uint32_t choice = random_below(8);
        if (choice < 4) return any_of(f.constants) + (choice == 0 ? random_below(3) - 1 : 0);
        return choice < 7 ? random_below(12) : random_below(256) - 128;
    }

    uint32_t integer_value(const Function& f, const Pool& pool) const {
        const uint32_t choice = random_below(16);
        if (!pool.values.empty()) {
            const uint32_t value = any_of(pool.values);
            if (choice < 12 || is_pointer(value)) return value;
        }
        if (choice < 13 || anyInteger_.values.empty()) return small_integer(f);
        return any_of(anyInteger_.values);
    }
    uint32_t float_value(const Pool& pool) const {
        const uint32_t choice = random_below(16);
        if (choice < 10 && !pool.values.empty()) return any_of(pool.values);
        if (choice < 13 && !anyFloat_.values.empty()) return any_of(anyFloat_.values);
        const float value = static_cast<float>(static_cast<int32_t>(random_below(4001)) - 2000) /
                            static_cast<float>(1u << random_below(12));
        uint32_t bits;
        std::memcpy(&bits, &value, 4);
        return bits;
    }

    // Changes one value of a structure the function may look at.
    void change_memory(const Function& f, const std::vector<uint32_t>& structures) {
        if (structures.empty()) return;
        uint32_t base = any_of(structures);
        if (random_below(3) == 0) {   // one structure further
            const uint32_t next = load<uint32_t>((base + any_of(f.offsets)) & ~3u);
            if (is_pointer(next)) base = next;
        }
        uint32_t at = base + (random_below(4) ? any_of(f.offsets) : random_below(512));
        if (!is_pointer(at) || (at > stackEnd_ - 0x8000 && at < stackEnd_ && (at < g_cpu.r[15] || at >= variablesEnd_))) return;
        const uint32_t word = load<uint32_t>(at & ~3u);
        if (is_pointer(word)) return;
        if (is_plain_float(word)) {
            at &= ~3u;
            const uint32_t bits = float_value(anyFloat_);
            store<uint32_t>(at, bits);
            note(" w:%x=%x", at, bits);
        } else {
            const uint32_t value = small_integer(f), size = random_below(3);
            if (size == 0) store<uint8_t>(at, static_cast<uint8_t>(value)), note(" b:%x=%x", at, value & 0xFF);
            if (size == 1) store<uint16_t>(at & ~1u, static_cast<uint16_t>(value)), note(" h:%x=%x", at & ~1u, value & 0xFFFF);
            if (size == 2) store<uint32_t>(at & ~3u, value), note(" w:%x=%x", at & ~3u, value);
        }
    }

    void note(const char* format, uint32_t a, uint32_t b) {
        char text[48];
        std::snprintf(text, sizeof text, format, a, b);
        notes_ += text;
    }

    void prepare(const Function& f) {
        notes_.clear();
        std::vector<uint32_t> structures, onStack;
        uint32_t integers = 0, floats = 0;
        // Variables of a caller: an address in the stack is replaced by one of these, as the callers of today have
        // their own things there.
        constexpr uint32_t kVariables = 8, kVariableBytes = 256;
        stackEnd_ = g_cpu.r[15] + 0x1000;
        variablesEnd_ = g_cpu.r[15];
        g_cpu.r[15] -= kVariables * kVariableBytes;
        const uint32_t variables = g_cpu.r[15];
        uint32_t used = 0;
        for (const Parameter& p : f.parameters) {
            if (p.kind == 'c') {
                structures.push_back(g_cpu.r[14]);
                for (uint32_t offset = 0; offset < 256; offset += 4) {
                    const uint32_t part = load<uint32_t>(g_cpu.r[14] + offset);
                    if (is_pointer(part)) structures.push_back(part);
                }
                continue;
            }
            const bool isFloat = p.kind == 'f';
            uint32_t value = isFloat ? float_value(p.values()) : integer_value(f, p.values());
            if (value > stackEnd_ - 0x8000 && value < stackEnd_) value = variables + kVariableBytes * (used++ % kVariables);
            const uint32_t slot = isFloat ? floats++ : integers++;
            note(isFloat ? " f%u=%x" : " a%u=%x", slot, value);
            if (is_pointer(value)) structures.insert(structures.end(), 4, value);   // more often than the context's
            if (slot >= (isFloat ? 8 : 4)) {
                onStack.push_back(value);
            } else if (isFloat) {
                g_cpu.fr.u[4 + slot] = value;
            } else {
                g_cpu.r[4 + slot] = value;
            }
        }
        g_cpu.r[15] -= 4 * static_cast<uint32_t>(onStack.size());
        for (size_t i = 0; i < onStack.size(); ++i) store<uint32_t>(g_cpu.r[15] + 4 * static_cast<uint32_t>(i), onStack[i]);
        if (random_below(4) != 0)
            for (uint32_t changes = 1 + random_below(5); changes > 0; --changes) change_memory(f, structures);
    }

    void call(Function& f) {
        constexpr uint32_t kEnough = 6;   // differences of one function
        if (!f.called || f.outcomes[1] + f.outcomes[4] >= kEnough || f.outcomes[2] >= 40) return;
        caller_ = pthread_self();
        alarm(2);
        const TrialResult result = try_call(f.address, [&] { prepare(f); });
        alarm(0);
        ++f.tried;
        if (result.signal != 0) {   // hangs (14) or crashes: not called again
            f.called = false;
            std::fprintf(stderr, "[fuzz] %s: signal %d in its %s |%s\n", f.name.c_str(), result.signal,
                         result.outcome == Trial::RewriteAbandoned ? "rewrite" : "original", notes_.c_str());
            return;
        }
        if (result.usedDevices) {   // a null or wild pointer: load/store reach main memory only
            ++f.usedDevices;
            return;
        }
        ++f.outcomes[static_cast<int>(result.outcome)];
        if (result.outcome == Trial::Different || result.outcome == Trial::RewriteAbandoned)
            std::fprintf(stderr, "[fuzz] %s in %s: %s |%s\n",
                         result.outcome == Trial::Different ? "MISMATCH" : "MISMATCH, only the rewrite stops,",
                         f.name.c_str(), result.detail.c_str(), notes_.c_str());
    }

    std::map<std::string, Pool> pools_;
    Pool anyInteger_, anyFloat_;
    std::vector<Function> functions_;
    std::vector<Function*> targets_;
    std::map<std::string, Function*> byName_;
    std::unordered_map<const void*, Function*> byPointer_;
    std::string notes_;
    uint32_t stackEnd_ = 0, variablesEnd_ = 0;
    uint64_t nextFrame_ = 0;
    size_t at_ = random_bits();
    static pthread_t caller_;   // the thread the calls are made in
};
pthread_t Fuzzer::caller_;
Fuzzer* g_fuzzer = nullptr;

}  // namespace

void fuzz_observe(const char* name, bool outermost) {
    static const char* const path = std::getenv("VS2_CHECK_FUZZ");
    if (!path) return;
    if (!g_fuzzer) {
        g_fuzzer = new Fuzzer(path);
        std::atexit([] { g_fuzzer->print_summary(); });
    }
    g_fuzzer->observe(name, outermost);
}

}  // namespace vs2::game
#endif
