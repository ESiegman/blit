#include "irqshare.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <tuple>

namespace blit {

namespace {

struct Tok {
    std::string s;
    u32 line = 0;
    bool ident = false;
};

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The bytes of a line's end a backslash at `i` joins to the next line (\n or \r\n), 0 if it is none.
size_t joined_line(std::string_view t, size_t i) {
    if (t[i] != '\\') return 0;
    const std::string_view rest = t.substr(i + 1);
    return rest.starts_with('\n') ? 1 : rest.starts_with("\r\n") ? 2 : 0;
}

// The text's tokens: names, numbers, and punctuation (two- and three-character
// operators kept whole); comments, strings and preprocessor lines left out.
std::vector<Tok> tokens(std::string_view t) {
    std::vector<Tok> out;
    u32 line = 1;
    bool line_start = true;
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '\n') {
            ++line, ++i, line_start = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
            ++i;
            continue;
        }
        if (c == '#' && line_start) {  // (a preprocessor line, its continuations too)
            while (i < t.size() && t[i] != '\n') {
                const size_t joined = joined_line(t, i);
                line += joined > 0, i += 1 + joined;
            }
            continue;
        }
        line_start = false;
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '/') {
            while (i < t.size() && t[i] != '\n') {
                const size_t joined = joined_line(t, i);
                line += joined > 0, i += 1 + joined;
            }
            continue;
        }
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
            i += 2;
            while (i + 1 < t.size() && !(t[i] == '*' && t[i + 1] == '/')) line += t[i++] == '\n';
            i += 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            const char q = c;
            ++i;
            while (i < t.size() && t[i] != q && t[i] != '\n') {
                const size_t joined = joined_line(t, i);
                line += joined > 0, i += joined ? 1 + joined : t[i] == '\\' ? 2 : 1;
            }
            ++i;
            out.push_back({"\"\"", line, false});
            continue;
        }
        if (word_char(c)) {
            size_t e = i;
            while (e < t.size() && word_char(t[e])) ++e;
            out.push_back({std::string(t.substr(i, e - i)), line, !std::isdigit(static_cast<unsigned char>(c))});
            i = e;
            continue;
        }
        static const char* const kOps[] = {"<<=", ">>=", "->", "++", "--", "==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", "::"};
        bool op = false;
        for (const char* o : kOps) {
            const size_t n = std::char_traits<char>::length(o);
            if (t.substr(i, n) == o) {
                out.push_back({o, line, false});
                i += n;
                op = true;
                break;
            }
        }
        if (!op) out.push_back({std::string(1, c), line, false}), ++i;
    }
    return out;
}

size_t match_close(const std::vector<Tok>& v, size_t open) {  // (the bracket that closes v[open]'s)
    const std::string& o = v[open].s;
    const std::string c = o == "{" ? "}" : o == "(" ? ")" : "]";
    int depth = 0;
    for (size_t i = open; i < v.size(); ++i) {
        if (v[i].s == o) ++depth;
        else if (v[i].s == c && --depth == 0) return i;
    }
    return v.size();
}

// Taken out of a declaration: its attributes, whose ( ) are no parameters
// (__attribute__((...)), __declspec(...), alignas(...), [[...]]).
void strip_attributes(std::vector<Tok>* v) {
    std::vector<Tok> out;
    for (size_t i = 0; i < v->size(); ++i) {
        const Tok& t = (*v)[i];
        const bool next = i + 1 < v->size();
        const bool called = next && (*v)[i + 1].s == "(" && (t.s == "__attribute__" || t.s == "__attribute" || t.s == "__declspec" || t.s == "alignas" || t.s == "_Alignas");
        if (called || (t.s == "[" && next && (*v)[i + 1].s == "[")) i = match_close(*v, called ? i + 1 : i);
        else out.push_back(t);
    }
    v->swap(out);
}

const std::set<std::string, std::less<>> kIrqOff = {"__disable_irq", "taskENTER_CRITICAL", "taskENTER_CRITICAL_FROM_ISR", "taskENTER_CRITICAL_ISR", "portENTER_CRITICAL",
                                                    "portENTER_CRITICAL_ISR", "portENTER_CRITICAL_SAFE", "taskDISABLE_INTERRUPTS", "portDISABLE_INTERRUPTS", "vPortEnterCritical",
                                                    "save_and_disable_interrupts", "critical_section_enter_blocking", "spin_lock_blocking", "noInterrupts", "__disable_interrupt",
                                                    "irq_lock", "portSET_INTERRUPT_MASK_FROM_ISR", "taskDISABLE_INTERRUPTS_FROM_ISR", "chSysLock", "osKernelLock"};
const std::set<std::string, std::less<>> kIrqOn = {"__enable_irq", "taskEXIT_CRITICAL", "taskEXIT_CRITICAL_FROM_ISR", "taskEXIT_CRITICAL_ISR", "portEXIT_CRITICAL",
                                                   "portEXIT_CRITICAL_ISR", "portEXIT_CRITICAL_SAFE", "taskENABLE_INTERRUPTS", "portENABLE_INTERRUPTS", "vPortExitCritical",
                                                   "restore_interrupts", "restore_interrupts_from_disabled", "critical_section_exit", "spin_unlock", "interrupts", "__enable_interrupt",
                                                   "irq_unlock", "portCLEAR_INTERRUPT_MASK_FROM_ISR", "chSysUnlock", "osKernelUnlock"};
const std::set<std::string, std::less<>> kLock = {"xSemaphoreTake", "xSemaphoreTakeRecursive", "osMutexAcquire", "osMutexWait", "pthread_mutex_lock", "k_mutex_lock", "mutex_enter_blocking",
                                                  "vTaskSuspendAll", "osSemaphoreAcquire", "recursive_mutex_enter_blocking", "chMtxLock"};
const std::set<std::string, std::less<>> kUnlock = {"xSemaphoreGive", "xSemaphoreGiveRecursive", "osMutexRelease", "pthread_mutex_unlock", "k_mutex_unlock", "mutex_exit",
                                                    "xTaskResumeAll", "osSemaphoreRelease", "recursive_mutex_exit", "chMtxUnlock"};
// Calls that make a function an entry point: which argument (from 0) it is, and as what.
struct Registrar {
    const char* call;
    int arg;
    IrqEntry::Kind kind;
};
constexpr Registrar kRegistrars[] = {
    {"xTaskCreate", 0, IrqEntry::kTask},
    {"xTaskCreateStatic", 0, IrqEntry::kTask},
    {"xTaskCreatePinnedToCore", 0, IrqEntry::kTask},
    {"xTaskCreateStaticPinnedToCore", 0, IrqEntry::kTask},
    {"xTaskCreateRestricted", 0, IrqEntry::kTask},
    {"osThreadNew", 0, IrqEntry::kTask},
    {"osThreadCreate", 0, IrqEntry::kTask},
    {"k_thread_create", 3, IrqEntry::kTask},
    {"pthread_create", 2, IrqEntry::kTask},
    {"multicore_launch_core1", 0, IrqEntry::kTask},
    {"xTimerCreate", 4, IrqEntry::kTask},  // (the timer service task runs it)
    {"irq_set_exclusive_handler", 1, IrqEntry::kIsr},
    {"irq_add_shared_handler", 1, IrqEntry::kIsr},
    {"gpio_set_irq_enabled_with_callback", 3, IrqEntry::kIsr},
    {"gpio_set_irq_callback", 0, IrqEntry::kIsr},
    {"gpio_add_raw_irq_handler", 1, IrqEntry::kIsr},
    {"add_repeating_timer_ms", 1, IrqEntry::kIsr},
    {"add_repeating_timer_us", 1, IrqEntry::kIsr},
    {"add_alarm_in_ms", 1, IrqEntry::kIsr},
    {"add_alarm_in_us", 1, IrqEntry::kIsr},
    {"gpio_isr_handler_add", 1, IrqEntry::kIsr},
    {"esp_intr_alloc", 2, IrqEntry::kIsr},
    {"attachInterrupt", 1, IrqEntry::kIsr},
    {"NVIC_SetVector", 1, IrqEntry::kIsr},
    {"IRQ_CONNECT", 2, IrqEntry::kIsr},
};

struct Access {
    std::string global;
    bool write = false, irq_off = false, locked = false;
    u32 line = 0;
};
struct Call {
    std::string callee;
    std::string of;       // (C::f()'s C; "::" for ::f())
    bool member = false;  // (x.f(), p->f(): of what class is not known)
    bool irq_off = false, locked = false;
    u32 line = 0;
};
struct Function {
    std::string name, path;
    std::string of;  // (C::f's C)
    u32 line = 0;
    bool interrupt_attr = false;  // (__attribute__((interrupt)), __irq, ISR(...))
    std::vector<Access> accesses;
    std::vector<Call> calls;
};

const std::set<std::string, std::less<>> kNotNames = {"if", "while", "for", "switch", "return", "sizeof", "do", "else", "case", "goto", "defined", "__attribute__", "alignof", "_Alignof", "typeof", "__typeof__", "decltype", "static_assert", "_Static_assert", "asm", "__asm__", "__asm"};
const std::set<std::string, std::less<>> kTypeWords = {"int", "char", "short", "long", "unsigned", "signed", "float", "double", "bool", "_Bool", "void", "auto", "struct", "union", "enum", "const", "volatile", "static", "register"};
// CMSIS's names for volatile (core_cm*.h).
const std::set<std::string, std::less<>> kVolatile = {"volatile", "__IO", "__I", "__O", "__IM", "__OM", "__IOM"};
const std::set<std::string, std::less<>> kQualifiers = {"static", "extern", "const", "constexpr", "inline", "register", "_Atomic", "thread_local", "_Thread_local", "__thread"};
bool type_like(const Tok& t) { return t.ident && (kTypeWords.contains(t.s) || t.s.ends_with("_t") || t.s.ends_with("_T") || t.s == "BaseType_t" || t.s == "TickType_t"); }
bool assign_op(const std::string& s) { return s == "=" || s == "+=" || s == "-=" || s == "*=" || s == "/=" || s == "%=" || s == "&=" || s == "|=" || s == "^=" || s == "<<=" || s == ">>=" || s == "++" || s == "--"; }

// The file's top level: its functions (their bodies read) and its variables.
void read_file(const IrqFile& f, std::vector<Function>* fns, std::vector<IrqGlobal>* globals, std::vector<std::pair<std::string, u32>>* bodies_at, std::vector<std::vector<Tok>>* bodies, std::vector<std::set<std::string>>* params) {
    const std::vector<Tok> v = tokens(f.text);
    size_t i = 0;
    std::vector<Tok> stmt;
    while (i < v.size()) {
        const Tok& t = v[i];
        if (t.s == "}") {  // (a namespace's or extern "C"'s end)
            ++i;
            stmt.clear();
            continue;
        }
        if (t.s == ";") {
            // A declaration: its variables (not a typedef's, not a prototype's).
            ++i;
            std::vector<Tok> s;
            s.swap(stmt);
            strip_attributes(&s);
            if (s.empty() || std::ranges::any_of(s, [](const Tok& x) { return x.s == "typedef" || x.s == "using" || x.s == "template"; })) continue;
            bool is_volatile = false, atomic = false, is_const = false, pointer = false;
            for (const Tok& x : s) {
                is_volatile |= kVolatile.contains(x.s);
                atomic |= x.s == "_Atomic" || x.s.starts_with("atomic_") || x.s == "atomic";
                is_const |= x.s == "const" || x.s == "constexpr";
                pointer |= x.s == "*";
            }
            // (Split at top-level commas; each part's name the last name before = or [.)
            size_t start = 0;
            int depth = 0;
            for (size_t k = 0; k <= s.size(); ++k) {
                if (k < s.size() && (s[k].s == "(" || s[k].s == "[" || s[k].s == "{")) ++depth;
                if (k < s.size() && (s[k].s == ")" || s[k].s == "]" || s[k].s == "}")) --depth;
                if (k < s.size() && !(depth == 0 && s[k].s == ",")) continue;
                std::string name;
                u32 line = 0;
                bool proto = false;
                for (size_t j = start; j < k; ++j) {
                    if (s[j].s == "=" || s[j].s == "[") break;
                    if (s[j].s == "(") {
                        if (j + 1 < k && s[j + 1].s == "*" && j + 2 < k && s[j + 2].ident) {  // a function pointer: (*name)(...)
                            name = s[j + 2].s, line = s[j + 2].line;
                        } else if (!name.empty()) {
                            proto = true;  // name(...): a function's prototype
                        }
                        break;
                    }
                    if (s[j].ident && !kTypeWords.contains(s[j].s) && s[j].s != "extern" && s[j].s != "inline") name = s[j].s, line = s[j].line;
                }
                if (!proto && !name.empty() && !(is_const && !pointer) && !kTypeWords.contains(name))
                    globals->push_back({name, f.path, line, is_volatile, atomic});
                start = k + 1;
            }
            continue;
        }
        if (t.s == "{") {
            const size_t close = match_close(v, i);
            // namespace X { / extern "C" {: their insides are the top level too.
            if ((!stmt.empty() && stmt[0].s == "namespace") || (stmt.size() == 2 && stmt[0].s == "extern")) {
                stmt.clear();
                ++i;
                continue;
            }
            bool interrupt_attr = false;
            for (const Tok& x : stmt) interrupt_attr |= x.s == "interrupt" || x.s == "__irq" || x.s == "__interrupt" || x.s == "ISR";
            strip_attributes(&stmt);
            // An initialized declaration, whatever its first word: an = outside
            // every bracket (a default argument's is inside).
            bool initialized = false;
            int nested = 0;
            for (const Tok& x : stmt) {
                if (x.s == "(" || x.s == "[") ++nested;
                if (x.s == ")" || x.s == "]") --nested;
                initialized |= nested == 0 && x.s == "=";
            }
            // A function, whatever its first word: a name, then its parameters, then the body.
            size_t paren = stmt.size();
            for (size_t k = 0; !initialized && k < stmt.size(); ++k) {
                if (stmt[k].s == "(" && k > 0 && stmt[k - 1].ident && !kNotNames.contains(stmt[k - 1].s)) {
                    paren = k;
                    break;
                }
            }
            // A type's definition: its keyword, after the qualifiers of what is declared with it.
            size_t first = 0;
            while (first < stmt.size() && (kQualifiers.contains(stmt[first].s) || kVolatile.contains(stmt[first].s))) ++first;
            const std::string word = first < stmt.size() ? stmt[first].s : std::string();
            const bool type_def = word == "typedef", aggregate = !initialized && (word == "struct" || word == "union" || word == "enum" || word == "class");
            if (paren < stmt.size() && !type_def) {
                Function fn;
                fn.name = stmt[paren - 1].s, fn.path = f.path, fn.line = stmt[paren - 1].line;
                fn.interrupt_attr = interrupt_attr;
                if (paren > 2 && stmt[paren - 2].s == "::" && stmt[paren - 3].ident) fn.of = stmt[paren - 3].s;
                // (AVR's ISR(TIMER1_OVF_vect) { }: every handler's macro is ISR, its vector its name.)
                if (fn.name == "ISR" && paren + 1 < stmt.size() && stmt[paren + 1].ident) fn.name = stmt[paren + 1].s;
                // Its parameters' names: each the last name before a , or ) at its depth.
                std::set<std::string> ps;
                int depth = 0;
                std::string last;
                for (size_t k = paren; k < stmt.size(); ++k) {
                    if (stmt[k].s == "(") ++depth;
                    else if (stmt[k].s == ")") --depth;
                    if (depth == 1 && stmt[k].ident) last = stmt[k].s;
                    if ((depth == 1 && stmt[k].s == ",") || (depth == 0 && stmt[k].s == ")")) {
                        if (!last.empty() && !kTypeWords.contains(last)) ps.insert(last);
                        last.clear();
                    }
                }
                fns->push_back(std::move(fn));
                bodies->emplace_back(v.begin() + static_cast<std::ptrdiff_t>(i) + 1, v.begin() + static_cast<std::ptrdiff_t>(std::min(close, v.size())));
                params->push_back(std::move(ps));
                bodies_at->emplace_back(f.path, v[i].line);
                stmt.clear();
                i = close + 1;
                continue;
            }
            // A struct's definition, an initializer: skipped, what follows kept (struct s {...} name;).
            if (aggregate) {
                stmt.resize(first);
                stmt.push_back({"struct", v[i].line, true});
            } else if (type_def) {
                stmt.push_back({"typedef", v[i].line, true});
            } else {
                stmt.push_back({"=", v[i].line, false});  // (an initializer: what is declared is before it)
            }
            i = close + 1;
            continue;
        }
        stmt.push_back(t);
        ++i;
    }
}

// A function's body: its accesses of the globals, its calls, and where
// interrupts were off or a mutex held (by the calls that do so, in order).
void read_body(Function* fn, const std::vector<Tok>& b, const std::set<std::string>& params, const std::set<std::string, std::less<>>& globals, std::vector<std::pair<std::string, std::pair<int, IrqEntry::Kind>>>* registered,
               std::vector<std::pair<std::string, std::string>>* registered_at) {
    int off = 0, locked = 0;
    std::set<std::string> locals = params;
    for (size_t i = 0; i < b.size(); ++i) {
        const Tok& t = b[i];
        if (!t.ident) continue;
        const bool called = i + 1 < b.size() && b[i + 1].s == "(";
        const bool member = i > 0 && (b[i - 1].s == "." || b[i - 1].s == "->"), qualified = i > 0 && b[i - 1].s == "::";
        if (member || qualified) {
            // (A member's or a class's own variable is no global here; a call of either is followed.)
            const std::string before = i > 1 && b[i - 2].ident ? b[i - 2].s : std::string();
            if (called) fn->calls.push_back({t.s, qualified ? (before.empty() ? std::string("::") : before) : member && before == "this" ? fn->of : std::string(), member && before != "this", off > 0, locked > 0, t.line});
            continue;
        }
        if (called) {
            if (kIrqOff.contains(t.s)) ++off;
            else if (kIrqOn.contains(t.s)) off = std::max(0, off - 1);
            else if (kLock.contains(t.s)) ++locked;
            else if (kUnlock.contains(t.s)) locked = std::max(0, locked - 1);
            else if (!kNotNames.contains(t.s)) fn->calls.push_back({t.s, {}, false, off > 0, locked > 0, t.line});
            // A registration: the function named in its argument.
            for (const Registrar& r : kRegistrars) {
                if (t.s != r.call) continue;
                const size_t close = match_close(b, i + 1);
                int arg = 0, depth = 0;
                for (size_t k = i + 2; k < close && k < b.size(); ++k) {
                    if (b[k].s == "(" || b[k].s == "[" || b[k].s == "{") ++depth;
                    else if (b[k].s == ")" || b[k].s == "]" || b[k].s == "}") --depth;
                    else if (depth == 0 && b[k].s == ",") ++arg;
                    else if (depth == 0 && arg == r.arg && b[k].ident && b[k].s != "void") {  // ((the first name: a cast's type is before it, rarely))
                        registered->push_back({b[k].s, {static_cast<int>(t.line), r.kind}});
                        registered_at->push_back({b[k].s, std::string(r.call) + " at " + fn->path + ":" + std::to_string(t.line)});
                        break;
                    }
                }
            }
            // (Its argument: &g, a global given to the call, may be written there.)
            continue;
        }
        // A local's declaration: a type-like word (or one and *) before the name, then = ; , [ or ).
        if (i > 0 && i + 1 < b.size() && (type_like(b[i - 1]) || (b[i - 1].s == "*" && i > 1 && type_like(b[i - 2]))) &&
            (b[i + 1].s == "=" || b[i + 1].s == ";" || b[i + 1].s == "," || b[i + 1].s == "[" || b[i + 1].s == ")")) {
            locals.insert(t.s);
            continue;
        }
        if (!globals.contains(t.s) || locals.contains(t.s)) continue;
        // Written: an assignment after it (past its members and indices), ++/-- before it, or its address given.
        size_t k = i + 1;
        while (k < b.size()) {
            if (b[k].s == "[") k = match_close(b, k) + 1;
            else if ((b[k].s == "." || b[k].s == "->") && k + 1 < b.size() && b[k + 1].ident) k += 2;
            else break;
        }
        const bool write = (k < b.size() && assign_op(b[k].s)) || (i > 0 && (b[i - 1].s == "++" || b[i - 1].s == "--")) || (i > 0 && b[i - 1].s == "&" && (i < 2 || !(b[i - 2].ident || b[i - 2].s == ")" || b[i - 2].s == "]")));
        const bool rmw = write && k < b.size() && b[k].s != "=";  // (+=, ++: read too)
        fn->accesses.push_back({t.s, write, off > 0, locked > 0, t.line});
        if (rmw) fn->accesses.push_back({t.s, false, off > 0, locked > 0, t.line});
    }
}

std::string kind_word(IrqEntry::Kind k) { return k == IrqEntry::kIsr ? "interrupt" : k == IrqEntry::kTask ? "task" : "main"; }

}  // namespace

IrqReport irq_share(const std::vector<IrqFile>& files) {
    IrqReport r;
    std::vector<Function> fns;
    std::vector<IrqGlobal> globals;
    std::vector<std::pair<std::string, u32>> at;
    std::vector<std::vector<Tok>> bodies;
    std::vector<std::set<std::string>> params;
    for (const IrqFile& f : files) read_file(f, &fns, &globals, &at, &bodies, &params);
    r.files = static_cast<u32>(files.size());
    r.functions = static_cast<u32>(fns.size());
    // (A name declared more than once, extern and defined: one global, where it is defined.)
    std::map<std::string, IrqGlobal> by_name;
    for (const IrqGlobal& g : globals) {
        auto [it, fresh] = by_name.try_emplace(g.name, g);
        if (!fresh) {
            it->second.is_volatile |= g.is_volatile;
            it->second.atomic |= g.atomic;
        }
    }
    // (Functions' names are not globals.)
    for (const Function& fn : fns) by_name.erase(fn.name);
    std::set<std::string, std::less<>> names;
    for (const auto& [n, g] : by_name) names.insert(n);
    std::vector<std::pair<std::string, std::pair<int, IrqEntry::Kind>>> registered;
    std::vector<std::pair<std::string, std::string>> registered_at;
    for (size_t k = 0; k < fns.size(); ++k) read_body(&fns[k], bodies[k], params[k], names, &registered, &registered_at);
    std::map<std::string, size_t> fn_at;
    std::map<std::string, std::vector<size_t>> fns_of;  // (every function of a name: each class has its own)
    for (size_t k = 0; k < fns.size(); ++k) fn_at.try_emplace(fns[k].name, k), fns_of[fns[k].name].push_back(k);
    // The functions a call may be of. x.f(): f of any class, as x's is not
    // known (never a plain function f: it would be a pointer's). C::f(): C's.
    // f(): of the caller's class, else a plain function. The last two, not
    // found so (a base class's, a namespace's): the first of that name.
    auto callees = [&](const Function& from, const Call& c) {
        std::vector<size_t> out;
        const auto of_name = fns_of.find(c.callee);
        if (of_name == fns_of.end() || c.of == "std") return out;
        if (c.member) {
            for (const size_t k : of_name->second)
                if (!fns[k].of.empty()) out.push_back(k);
            return out;
        }
        for (const std::string& of : {c.of.empty() ? from.of : c.of, std::string()})
            for (const size_t k : of_name->second)
                if (fns[k].of == of) return std::vector<size_t>{k};
        return std::vector<size_t>{of_name->second.front()};
    };
    // The entry points.
    std::set<std::string> taken;
    auto add_entry = [&](const std::string& name, IrqEntry::Kind kind, const std::string& why) {
        const auto f = fn_at.find(name);
        if (f == fn_at.end() || !taken.insert(name).second) return;
        r.entries.push_back({name, kind, why, fns[f->second].path, fns[f->second].line});
    };
    for (const char* m : {"main", "app_main", "setup", "loop"}) add_entry(m, IrqEntry::kMain, std::string(m) == "app_main" ? "ESP-IDF's main task" : std::string(m) == "main" ? "the program's start" : "Arduino's");
    for (const auto& [name, why] : registered_at) {
        const auto it = std::ranges::find_if(registered, [&](const auto& x) { return x.first == name; });
        add_entry(name, it->second.second, why);
    }
    for (const Function& fn : fns) {
        if (fn.name.ends_with("_IRQHandler") || (fn.name.ends_with("_Handler") && fn.name != "Default_Handler") || fn.name.ends_with("_ISR") || fn.name.ends_with("_isr") || fn.name.starts_with("isr_"))
            add_entry(fn.name, IrqEntry::kIsr, "an interrupt handler's name");
        else if (fn.interrupt_attr) add_entry(fn.name, IrqEntry::kIsr, "marked as an interrupt");
        else if (fn.name.starts_with("HAL_") && fn.name.ends_with("Callback")) add_entry(fn.name, IrqEntry::kIsr, "a HAL callback, called from an interrupt");
    }
    std::ranges::stable_sort(r.entries, [](const IrqEntry& a, const IrqEntry& b) { return a.kind > b.kind; });  // (main, tasks, then interrupts)
    // Each entry point's reach: its functions, whether interrupts were off or a mutex held on the way in.
    std::vector<std::map<std::string, IrqUse>> use(r.entries.size());
    for (size_t e = 0; e < r.entries.size(); ++e) {
        std::set<std::tuple<size_t, bool, bool>> seen;
        struct Step {
            size_t fn;
            bool off, locked;
            std::string via;
        };
        std::vector<Step> todo = {{fn_at[r.entries[e].name], false, false, r.entries[e].name}};
        while (!todo.empty()) {
            const Step s = std::move(todo.back());
            todo.pop_back();
            if (!seen.insert({s.fn, s.off, s.locked}).second || seen.size() > 20000) continue;
            const Function& fn = fns[s.fn];
            for (const Access& a : fn.accesses) {
                IrqUse& u = use[e][a.global];
                const bool off = s.off || a.irq_off, locked = s.locked || a.locked;
                (a.write ? u.write : u.read) = true;
                if (!off) {
                    if (u.at_path.empty() || (a.write && !u.open_write)) u.at_path = fn.path, u.at_line = a.line, u.via = s.via;  // (a write's place before a read's)
                    (a.write ? u.open_write : u.open_read) = true;
                    if (!locked) (a.write ? u.bare_write : u.bare_read) = true;
                }
            }
            for (const Call& c : fn.calls)
                for (const size_t k : callees(fn, c)) {
                    // (An entry point called from another (a callback) is its own entry too; it's followed all the same.)
                    todo.push_back({k, s.off || c.irq_off, s.locked || c.locked, s.via + " > " + c.callee});
                }
        }
    }
    // The globals two or more entry points use, and the candidates among them.
    for (const auto& [name, g] : by_name) {
        std::vector<size_t> who;
        for (size_t e = 0; e < r.entries.size(); ++e)
            if (use[e].contains(name)) who.push_back(e);
        if (who.size() < 2) continue;
        const size_t gi = r.globals.size();
        r.globals.push_back(g);
        (void)gi;
        if (g.atomic) continue;
        const auto& E = r.entries;
        std::set<std::pair<size_t, size_t>> said;
        bool unvolatile_said = false;
        for (const size_t a : who) {
            const IrqUse& ua = use[a].at(name);
            for (const size_t b : who) {
                if (a == b || said.contains({a, b})) continue;
                const IrqUse& ub = use[b].at(name);
                if (E[a].kind == IrqEntry::kIsr && ua.write) {
                    // An interrupt writes it; another uses it with interrupts on.
                    if (E[b].kind != IrqEntry::kIsr && (ub.open_read || ub.open_write)) {
                        said.insert({a, b});
                        r.candidates.push_back({name,
                                                E[a].name + " (an interrupt) writes " + name + "; " + E[b].name + " (" + kind_word(E[b].kind) + ") " + (ub.open_write ? "writes" : "reads") + " it with interrupts on" + (ub.via.find(" > ") != std::string::npos ? ", through " + ub.via : std::string()) +
                                                    (ub.open_write && ub.open_read ? ": a read-modify-write the interrupt can land in the middle of" : ""),
                                                ub.at_path, ub.at_line, false});
                    } else if (E[b].kind == IrqEntry::kIsr && (ub.open_write || ub.open_read)) {
                        said.insert({a, b}), said.insert({b, a});
                        r.candidates.push_back({name, E[a].name + " and " + E[b].name + " (both interrupts) use " + name + " and " + E[a].name + " writes it: a race if one can preempt the other (their priorities differ)", ua.at_path,
                                                ua.at_line, true});
                    }
                    if (!g.is_volatile && !unvolatile_said && E[b].kind != IrqEntry::kIsr && ub.read) {
                        unvolatile_said = true;
                        r.candidates.push_back({name, name + " is written by an interrupt (" + E[a].name + ") and read by " + E[b].name + " but isn't volatile: the compiler may keep it in a register and never see the change", g.path, g.line, false});
                    }
                } else if (E[a].kind != IrqEntry::kIsr && ua.open_write && E[b].kind == IrqEntry::kIsr && ub.read && !ub.write) {
                    said.insert({a, b});
                    r.candidates.push_back({name, E[a].name + " (" + kind_word(E[a].kind) + ") writes " + name + " with interrupts on while " + E[b].name + " (an interrupt) reads it: fine for one aligned word, not for a struct, a 64-bit value or several globals meant to change together",
                                            ua.at_path, ua.at_line, true});
                } else if (E[a].kind != IrqEntry::kIsr && E[b].kind != IrqEntry::kIsr && b > a && (ua.bare_write || ub.bare_write) && (ua.bare_read || ua.bare_write) && (ub.bare_read || ub.bare_write)) {
                    said.insert({a, b}), said.insert({b, a});
                    const IrqUse& w = ua.bare_write ? ua : ub;
                    r.candidates.push_back({name, E[a].name + " and " + E[b].name + (E[a].kind == E[b].kind ? std::string(" (both tasks)") : " (" + kind_word(E[a].kind) + " and " + kind_word(E[b].kind) + ")") + " both use " + name + ", " +
                                                    (ua.bare_write && ub.bare_write ? "both writing it" : "one writing it") + " (" + w.via + "), with no critical section or mutex: a race where they run at once (RTOS tasks, two cores)",
                                            w.at_path, w.at_line, false});
                }
            }
        }
    }
    r.uses.assign(r.entries.size(), {});
    for (size_t e = 0; e < r.entries.size(); ++e)
        for (const IrqGlobal& g : r.globals) r.uses[e].push_back(use[e].contains(g.name) ? use[e].at(g.name) : IrqUse{});
    std::ranges::stable_sort(r.candidates, [](const IrqCandidate& a, const IrqCandidate& b) { return a.weak < b.weak; });
    return r;
}

std::string irq_share_markdown(const IrqReport& r, const std::function<std::string(const std::string&, u32)>& link) {
    auto esc = [](const std::string& s) {
        std::string out;
        for (const char c : s) {
            if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`') out += '\\';
            out += c;
        }
        return out;
    };
    std::string md = "# Which interrupts and tasks share which globals\n\nRead from " + std::to_string(r.files) + " C/C++ files, " + std::to_string(r.functions) +
                     " functions. These are candidates, not proof: the sources are read by their words, with no preprocessor or types, calls through pointers aren't followed, and functions written inside a class's body aren't read.\n\n";
    if (r.entries.empty()) return md + "No entry points found: no main, no interrupt handler (`*_IRQHandler`, `*_Handler`, registered with the SDK), no RTOS task (`xTaskCreate`, `osThreadNew`, ...).\n";
    md += "## Candidates\n\n";
    if (r.candidates.empty()) md += "None found.\n\n";
    for (const IrqCandidate& c : r.candidates) md += "- " + std::string(c.weak ? "(worth a look) " : "") + esc(c.what) + ". " + link(c.path, c.line) + "\n";
    md += "\n## The grid\n\nEach entry point against each global two or more of them use: R read, W written; ! where some of it is with interrupts on, \xC2\xB7 where all of it is in a critical section.\n\n";
    if (r.globals.empty()) md += "No global is used by more than one entry point.\n\n";
    else {
        md += "| Entry point | Kind |";
        for (const IrqGlobal& g : r.globals) md += " " + esc(g.name) + (g.atomic ? " (atomic)" : g.is_volatile ? "" : " (not volatile)") + " |";
        md += "\n|---|---|";
        for (size_t k = 0; k < r.globals.size(); ++k) md += ":-:|";
        md += "\n";
        for (size_t e = 0; e < r.entries.size(); ++e) {
            md += "| " + esc(r.entries[e].name) + " | " + kind_word(r.entries[e].kind) + " |";
            for (const IrqUse& u : r.uses[e]) {
                std::string cell = std::string(u.read ? "R" : "") + (u.write ? "W" : "");
                if (!cell.empty()) cell += u.open_read || u.open_write ? "!" : "\xC2\xB7";
                md += " " + cell + " |";
            }
            md += "\n";
        }
        md += "\n";
    }
    md += "## Entry points\n\n";
    for (const IrqEntry& e : r.entries) md += "- **" + esc(e.name) + "** (" + kind_word(e.kind) + "): " + esc(e.why) + ". " + link(e.path, e.line) + "\n";
    md += "\nCritical sections are recognized by the calls that open and close them: `__disable_irq`/`__enable_irq`, `taskENTER_CRITICAL`/`taskEXIT_CRITICAL` and their `_FROM_ISR` forms, "
          "`portENTER_CRITICAL`/`portEXIT_CRITICAL` (ESP-IDF), `save_and_disable_interrupts`/`restore_interrupts` and `critical_section_enter_blocking`/`critical_section_exit` (Pico SDK). "
          "Mutexes (`xSemaphoreTake`/`xSemaphoreGive`, `osMutexAcquire`/`osMutexRelease`, `vTaskSuspendAll`/`xTaskResumeAll`) protect against other tasks but not interrupts.\n";
    return md;
}

}  // namespace blit
