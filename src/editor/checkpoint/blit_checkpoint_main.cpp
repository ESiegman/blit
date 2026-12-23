// The main program of a Verilator model with checkpoints (blit writes this
// file: it is made again at each run): what `verilator --binary` would
// write, and between two times of the simulation a checkpoint saved, or the
// one restarted from put back. The variables are those the model shows by
// name (blit.vlt says which: public_flat_rw).
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "blit_model.h"
#include "verilated.h"
#include "verilated_syms.h"

#include "blit_checkpoint.h"

namespace {

const char kCut[] = "blit_checkpoint_cut";

// A name as the source has it: Verilator writes g[0].x as g__BRA__0__KET____DOT__x.
std::string plain(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s.compare(i, 7, "__BRA__") == 0) out += '[', i += 7;
        else if (s.compare(i, 7, "__KET__") == 0) out += ']', i += 7;
        else if (s.compare(i, 7, "__DOT__") == 0) out += '.', i += 7;
        else out += s[i++];
    }
    return out;
}

char* data(const blit_var* v, uint32_t word) {
    const VerilatedVar* const x = static_cast<const VerilatedVar*>(v->at);
    return static_cast<char*>(x->datap()) + static_cast<size_t>(x->entSize()) * word;
}

// How many bits a value has (newer Verilators say it of all its packed ranges, older ones of the one).
template <class V> auto bits_of(const V& v, int) -> decltype(static_cast<uint32_t>(v.entBits())) { return v.entBits(); }
template <class V> uint32_t bits_of(const V& v, long) { return static_cast<uint32_t>(v.elements(0)); }

// A scope's variables; `root` and `module`: the instance they are under, and what it is of.
void scope(const VerilatedScope& s, const std::string& path, const std::string& root, const std::string& module, bool cut) {
    if (!s.varsp()) return;
    for (const auto& [name, var] : *s.varsp()) {
        const VerilatedVarType type = var.vltype();
        if (var.isParam() || type == VLVT_STRING || type == VLVT_PTR || type == VLVT_UNKNOWN || !var.entSize()) continue;
        const std::string whole = path + "." + plain(name);
        const uint32_t bits = type == VLVT_REAL ? 64 : bits_of(var, 0);
        blit_add(whole.c_str(), module.c_str(), whole.c_str() + root.size() + 1, bits, static_cast<uint32_t>(var.totalSize() / var.entSize()), cut, const_cast<VerilatedVar*>(&var));
    }
}

// What a scope is in: the instance it is, or is a block of, and that one's module.
struct Place {
    std::string root, module;
};
Place place_of(const std::string& path, const blit_pairs& instances) {
    Place p;
    for (size_t i = 0; i <= path.size();) {
        const size_t dot = std::min(path.find('.', i), path.size());
        std::string name = path.substr(i, dot - i);
        name = name.substr(0, name.find('['));
        const char* const is = i ? blit_said(&instances, (p.module + "." + name).c_str()) : name.c_str();
        if (is) p.root = path.substr(0, dot), p.module = std::string(is);
        i = dot + 1;
    }
    return p;
}

// The scopes the model shows that are a cut's or in the design beside one.
void list(VerilatedContext& context) {
    const blit_pairs instances = blit_pairs_read("instances.txt");
    std::map<std::string, const VerilatedScope*> scopes;
    if (const VerilatedScopeNameMap* const all = context.scopeNameMap())
        for (const auto& [name, s] : *all) {
            std::string path = plain(name);
            if (path.compare(0, 4, "TOP.") == 0) path.erase(0, 4);
            scopes.emplace(path, s);
        }
    std::vector<std::string> designs;
    for (const auto& [path, s] : scopes) {
        const size_t dot = path.rfind('.');
        const std::string own = path.substr(dot == std::string::npos ? 0 : dot + 1);
        if (own.compare(0, sizeof kCut - 1, kCut) != 0) continue;
        scope(*s, path, path, kCut, true);
        designs.push_back(path.substr(0, path.size() - own.size()) + own.substr(sizeof kCut));
    }
    for (const auto& [path, s] : scopes)
        for (const std::string& d : designs) {
            if (path != d && path.compare(0, d.size() + 1, d + ".") != 0) continue;
            const Place p = place_of(path, instances);
            scope(*s, path, p.root, p.module, false);
            break;
        }
}

}  // namespace

static void blit_get(const blit_var* v, uint32_t word, uint32_t* a, uint32_t* b) {
    const uint32_t c = blit_chunks(v);
    std::memset(a, 0, c * sizeof *a);
    std::memset(b, 0, c * sizeof *b);
    std::memcpy(a, data(v, word), std::min<size_t>(c * sizeof *a, static_cast<const VerilatedVar*>(v->at)->entSize()));
}

static void blit_put(const blit_var* v, uint32_t word, const uint32_t* a, const uint32_t* b) {
    const uint32_t c = blit_chunks(v);
    uint32_t known[64], *w = c <= 64 ? known : static_cast<uint32_t*>(blit_room(nullptr, c * sizeof *w));
    for (uint32_t i = 0; i < c; ++i) w[i] = a[i] & ~b[i];
    std::memcpy(data(v, word), w, std::min<size_t>(c * sizeof *w, static_cast<const VerilatedVar*>(v->at)->entSize()));
    if (w != known) std::free(w);
}

int main(int argc, char** argv) {
    Verilated::debug(0);
    const std::unique_ptr<VerilatedContext> context{new VerilatedContext};
    context->threads(blit_threads);
    context->traceEverOn(true);
    context->commandArgs(argc, argv);
    const std::unique_ptr<blit_model> top{new blit_model{context.get(), ""}};
    const bool asked = blit_begin(context->timeprecision());
    if (asked) {
        list(*context);
        blit_listed();
    }
    // (No waves of the design asleep. The first moment written has every
    // signal, and the ones after it what the model has seen change, which is
    // not what is put back: so none is written before it is.)
    bool asleep = asked && blit.from, waves = false;
    while (!context->gotFinish()) {
        top->eval_step();
        if (asleep) waves = waves || top->rootp->vlSymsp->__Vm_dumping, top->rootp->vlSymsp->__Vm_dumping = false;
        top->eval_end_step();
        bool woken = false;
        const uint64_t next = top->eventsPending() ? top->nextTimeSlot() : BLIT_NEVER;
        while (asked && !context->gotFinish() && blit_due() != BLIT_NEVER && blit_due() < next && (next != BLIT_NEVER || blit_due() <= context->time())) {
            const uint64_t t = blit_due();
            context->time(t);
            if (!blit.from) {
                blit_save(t);
                continue;
            }
            for (int pass = 0; blit_put_back(pass); ++pass) top->eval_step();
            blit_woken();
            blit.wake = BLIT_NEVER;
            asleep = false, woken = true;
            top->rootp->vlSymsp->__Vm_dumping = waves;
        }
        if (woken) continue;  // (what the testbench does about it may come before the next thing it was to do)
        if (next == BLIT_NEVER) break;
        context->time(next);
    }
    top->final();
#if VM_COVERAGE
    context->coveragep()->write();
#endif
    context->statsPrintSummary();
    return 0;
}
