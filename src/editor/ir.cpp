#include "ir.hpp"

#include <algorithm>
#include <utility>

#include "ircompilers.hpp"

namespace blit {

// ---------------------------------------------------------------- an IR's text, read

namespace {

// IrInk's captures, from its second on (style 1).
const std::vector<std::string>& ink_captures() {
    static const std::vector<std::string> names{"keyword", "type", "number", "string", "constant", "function", "variable.builtin", "variable", "label", "attribute", "comment", "punctuation"};
    return names;
}

}  // namespace

const IrName* IrText::name_at(u64 at) const {
    auto it = std::ranges::upper_bound(names, at, {}, [](const IrName& n) { return static_cast<u64>(n.at); });
    if (it == names.begin()) return nullptr;
    --it;
    return at <= static_cast<u64>(it->at) + it->len ? &*it : nullptr;
}

const IrFunction* IrText::function_at(u64 at) const {
    auto it = std::ranges::upper_bound(functions, at, {}, [](const IrFunction& f) { return static_cast<u64>(f.at); });
    if (it == functions.begin()) return nullptr;
    --it;
    return at <= it->end ? &*it : nullptr;
}

IrReader::IrReader(std::string_view text) : text_(text), open_(1), out_(std::make_shared<IrText>()) {}

void IrReader::ink(size_t from, size_t to, IrInk ink) {
    // (A run that starts where the last one ended takes the place of its plain end.)
    if (!read_.off.empty()) from = std::max<size_t>(from, read_.off.back());
    if (from >= to) return;
    const u8 style = static_cast<u8>(ink);
    if (!read_.off.empty() && read_.off.back() == from) read_.style.back() = style;
    else read_.off.push_back(static_cast<u32>(from)), read_.style.push_back(style);
    read_.off.push_back(static_cast<u32>(to));
    read_.style.push_back(0);
}

void IrReader::open() { open_.emplace_back(); }

// What the scope does not define is one of the scope around it.
void IrReader::close() {
    if (open_.size() < 2) return;
    Scope in = std::move(open_.back());
    open_.pop_back();
    for (auto& [key, id] : in.things) {
        if (out_->things[id].def != ~0u) continue;
        const auto [at, fresh] = open_.back().things.try_emplace(key, id);
        if (!fresh) into_[id] = at->second;
    }
}

u32 IrReader::thing(Scope& s, std::string_view key) {
    const auto [at, fresh] = s.things.try_emplace(std::string(key), static_cast<u32>(out_->things.size()));
    if (fresh) {
        out_->things.push_back({std::string(key), ~0u, 0});
        into_.push_back(at->second);
    }
    return at->second;
}

void IrReader::note(std::string_view key, size_t at, size_t len, bool def, u32 out) {
    Scope& s = open_[open_.size() - 1 - std::min<size_t>(out, open_.size() - 1)];
    const u32 id = thing(s, key);
    IrThing& t = out_->things[id];
    if (def && t.def != ~0u) def = false;  // (written again: the first is its definition)
    if (def) t.def = static_cast<u32>(at);
    out_->names.push_back({static_cast<u32>(at), static_cast<u32>(len), id, def});
}

void IrReader::define_unwritten(std::string_view key, size_t at) {
    const auto it = open_.back().things.find(std::string(key));
    if (it != open_.back().things.end() && out_->things[it->second].def == ~0u) out_->things[it->second].def = static_cast<u32>(at);
}

void IrReader::fold(size_t header, size_t last) {
    if (last > header) read_.shape.folds.push_back({static_cast<u32>(header), static_cast<u32>(last)});
}

void IrReader::symbol(std::string_view name, u8 kind, size_t start, size_t end, size_t name_at) {
    SyntaxScope s;
    s.name = std::string(name);
    s.kind = kind;
    s.start = start;
    s.end = end;
    s.name_at = name_at;
    read_.shape.scopes.push_back(std::move(s));
}

void IrReader::function(std::string_view name, size_t at, size_t name_at) {
    if (in_function_) function_end(at);
    in_function_ = true;
    IrFunction f;
    f.name = std::string(name);
    f.at = static_cast<u32>(at), f.name_at = static_cast<u32>(name_at);
    out_->functions.push_back(std::move(f));
}

u32 IrReader::block(std::string_view key, std::string_view name, size_t at, bool from_above) {
    if (!in_function_) return 0;
    std::vector<IrBlock>& blocks = out_->functions.back().blocks;
    const u32 id = static_cast<u32>(blocks.size());
    if (id) blocks.back().end = static_cast<u32>(at);
    if (id && from_above) link(id - 1, id);
    blocks.push_back({std::string(name), static_cast<u32>(at), static_cast<u32>(at), {}});
    if (!key.empty()) also(key);
    return id;
}

void IrReader::also(std::string_view key) {
    if (in_function_ && !out_->functions.back().blocks.empty()) blocks_.try_emplace(std::string(key), static_cast<u32>(out_->functions.back().blocks.size() - 1));
}

void IrReader::way(std::string_view key, std::string_view when) {
    if (in_function_ && !out_->functions.back().blocks.empty()) ways_.push_back({static_cast<u32>(out_->functions.back().blocks.size() - 1), ~0u, std::string(key), std::string(when)});
}

void IrReader::link(u32 from, u32 to, std::string_view when) {
    if (in_function_) ways_.push_back({from, to, {}, std::string(when)});
}

void IrReader::call(std::string_view name, size_t at) {
    if (!in_function_) return;
    if (name.empty()) ++out_->functions.back().indirect;
    else out_->functions.back().calls.push_back({std::string(name), static_cast<u32>(at)});
}

void IrReader::function_end(size_t end) {
    if (!std::exchange(in_function_, false)) return;
    IrFunction& f = out_->functions.back();
    f.end = static_cast<u32>(std::min(end, text_.size()));
    if (!f.blocks.empty()) f.blocks.back().end = f.end;
    for (IrBlock& b : f.blocks) {
        const size_t last = text_.substr(b.at, b.end - b.at).find_last_not_of(" \t\r\n");
        b.end = b.at + (last == std::string_view::npos ? 0 : static_cast<u32>(last + 1));
    }
    for (const Way& w : ways_) {
        u32 to = w.to;
        if (to == ~0u) {
            const auto b = blocks_.find(w.key);
            if (b == blocks_.end()) continue;
            to = b->second;
        }
        if (w.from >= f.blocks.size() || to >= f.blocks.size()) continue;
        // (Two ways to one block are one, taken when either is.)
        std::vector<IrWay>& ways = f.blocks[w.from].ways;
        const auto had = std::ranges::find(ways, to, &IrWay::to);
        if (had == ways.end()) ways.push_back({to, w.when});
        else if (had->when.empty() || w.when.empty()) had->when.clear();
        else had->when += ", " + w.when;
    }
    ways_.clear();
    blocks_.clear();
}

TextRead IrReader::take() {
    function_end(text_.size());
    while (open_.size() > 1) close();
    // Each name's thing: its own, or the one of a scope further out it was found to be.
    // (An outer scope's thing can itself have been found to be one further out still.)
    for (u32 id = 0; id < into_.size(); ++id) {
        u32 to = id;
        while (into_[to] != to) to = into_[to];
        for (u32 at = id; into_[at] != to;) at = std::exchange(into_[at], to);
    }
    std::ranges::stable_sort(out_->names, {}, &IrName::at);
    for (IrName& n : out_->names) {
        n.of = into_[n.of];
        if (!n.def) ++out_->things[n.of].uses;
    }
    // Whose code each call goes to: a function here, one declared or named
    // nowhere, or (a name the caller itself defines) what a pointer holds.
    std::unordered_map<u32, u32> starts;  // (where a function's name is, to which it is)
    for (u32 f = 0; f < out_->functions.size(); ++f) starts.emplace(out_->functions[f].name_at, f);
    for (IrFunction& f : out_->functions)
        std::erase_if(f.calls, [&](IrCall& c) {
            if (const IrName* n = out_->name_at(c.at); n && n->at == c.at) c.def = out_->things[n->of].def;
            if (const auto to = starts.find(c.def); to != starts.end()) return c.callee = to->second, false;
            if (c.def == ~0u || c.def < f.at || c.def >= f.end) return false;
            ++f.indirect;
            return true;
        });
    // At most one fold a line, the largest, and those in order.
    std::vector<SyntaxFold>& folds = read_.shape.folds;
    std::ranges::stable_sort(folds, [](const SyntaxFold& a, const SyntaxFold& b) { return a.header != b.header ? a.header < b.header : a.last > b.last; });
    folds.erase(std::ranges::unique(folds, {}, &SyntaxFold::header).begin(), folds.end());
    std::ranges::stable_sort(read_.shape.scopes, {}, &SyntaxScope::start);
    // The brackets that pair up, those in strings and comments aside.
    std::vector<std::pair<u64, u64>>& pairs = read_.shape.pairs;
    std::vector<size_t> open;  // (places in pairs)
    size_t run = 0;
    for (size_t i = 0; i < text_.size(); ++i) {
        while (run < read_.off.size() && read_.off[run] <= i) ++run;
        const IrInk ink = run ? static_cast<IrInk>(read_.style[run - 1]) : IrInk::kPlain;
        if (ink == IrInk::kString || ink == IrInk::kComment) {
            i = (run < read_.off.size() ? read_.off[run] : text_.size()) - 1;
            continue;
        }
        const char c = text_[i];
        if (c == '(' || c == '[' || c == '{') {
            open.push_back(pairs.size());
            pairs.emplace_back(i, ~0ull);
        } else if ((c == ')' || c == ']' || c == '}') && !open.empty()) {
            const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
            if (text_[pairs[open.back()].first] != want) continue;
            pairs[open.back()].second = i;
            open.pop_back();
        }
    }
    std::erase_if(pairs, [](const auto& p) { return p.second == ~0ull; });
    read_.facts = out_;
    return std::move(read_);
}

// ---------------------------------------------------------------- a compiler's output, shown

namespace {

// A line whose node is inside those found so far (which it takes the place
// of), or has the same piece of the source.
void take_smaller(const std::vector<IrSpan>& spans, std::vector<u32>& found, u32 k) {
    if (!found.empty()) {
        const IrSpan &a = spans[k], &b = spans[found[0]];
        if (a.from < b.from || b.to < a.to) return;
        if (a.from != b.from || a.to != b.to) found.clear();
    }
    found.push_back(k);
}

}  // namespace

std::vector<u32> ir_nodes_around(const std::vector<IrSpan>& spans, const IrSpan& piece) {
    std::vector<u32> found;
    for (u32 k = 0; k < spans.size(); ++k)
        if (spans[k].own && spans[k].from <= piece.from && piece.to <= spans[k].to) take_smaller(spans, found, k);
    return found;
}

std::vector<u32> ir_nodes_at(const std::vector<IrSpan>& spans, IrPlace at) {
    std::vector<u32> ended, on;
    for (u32 k = 0; k < spans.size(); ++k) {
        const IrSpan& s = spans[k];
        if (!s.own || at < s.from || s.to < at) continue;
        take_smaller(spans, at < s.to ? on : ended, k);
    }
    // (The end of a name is on it, as the cursor after a word is on the word; not where another node starts.)
    if (ended.empty()) return on;
    if (on.empty()) return ended;
    const IrSpan &e = spans[ended[0]], &o = spans[on[0]];
    return o.from <= e.from && e.to <= o.to && o.from != at ? ended : on;
}

// ---------------------------------------------------------------- the command that makes it

CompilerName compiler_name(std::string_view program) {
    CompilerName n;
    const size_t slash = program.find_last_of('/');
    if (slash != std::string_view::npos) n.dir = std::string(program.substr(0, slash + 1)), program.remove_prefix(slash + 1);
    size_t dash = program.find_last_of('-');
    if (dash != std::string_view::npos && dash + 1 < program.size() && program.substr(dash + 1).find_first_not_of("0123456789.") == std::string_view::npos) {
        n.version = std::string(program.substr(dash + 1));
        program = program.substr(0, dash);
        dash = program.find_last_of('-');
    }
    if (dash != std::string_view::npos) n.target = std::string(program.substr(0, dash)), program.remove_prefix(dash + 1);
    n.kind = std::string(program);
    n.cxx = n.kind.ends_with("++");
    return n;
}

std::string compile_target(const std::vector<std::string>& command) {
    std::string target;
    for (size_t i = 1; i < command.size(); ++i) {
        if (command[i].starts_with("--target=")) target = command[i].substr(9);
        else if (command[i] == "-target" && i + 1 < command.size()) target = command[++i];
    }
    return !target.empty() || command.empty() ? target : compiler_name(command[0]).target;
}

std::vector<std::string> portable_options(const std::vector<std::string>& command) {
    // Options with their word after them, and those with it joined on.
    static const char* const kPairs[] = {"-I", "-D", "-U", "-isystem", "-iquote", "-idirafter", "-include", "-imacros", "-isysroot", "--sysroot", "-x"};
    static const char* const kStarts[] = {"-I", "-D", "-U", "-O", "-std=", "--sysroot=", "-isystem", "-iquote", "-m"};
    static const char* const kWhole[] = {"-ansi", "-pthread", "-nostdinc", "-nostdinc++", "-ffreestanding", "-fno-exceptions", "-fexceptions", "-fno-rtti", "-frtti",
                                         "-fno-builtin", "-fshort-enums", "-fsigned-char", "-funsigned-char", "-ffast-math", "-fno-strict-aliasing", "-fwrapv",
                                         "-fno-inline", "-fomit-frame-pointer", "-fno-omit-frame-pointer", "-fPIC", "-fpic", "-fPIE", "-fpie", "-fno-pic", "-fno-pie",
                                         "-ffunction-sections", "-fdata-sections", "-fno-threadsafe-statics", "-fopenmp", "-g"};
    static const char* const kDropped[] = {"-o", "-MF", "-MT", "-MQ", "-target", "-Xclang", "-Xpreprocessor", "-Xassembler", "-Xlinker", "-mllvm", "--param", "-arch", "-L", "-T"};  // (and their words)
    std::vector<std::string> out;
    for (size_t i = 1; i < command.size(); ++i) {
        const std::string& w = command[i];
        auto is = [&](const char* o) { return w == o; };
        if (std::ranges::any_of(kDropped, is)) {
            ++i;
        } else if (std::ranges::any_of(kPairs, is)) {
            out.push_back(w);
            if (i + 1 < command.size()) out.push_back(command[++i]);
        } else if (!w.starts_with('-') ? !w.starts_with('@') : std::ranges::any_of(kWhole, is) || std::ranges::any_of(kStarts, [&](const char* o) { return w.starts_with(o); })) {
            out.push_back(w);
        }
    }
    return out;
}

namespace {

struct Added {
    int order;
    std::unique_ptr<const IrAdapter> ir;
};
std::vector<Added>& added() {
    static std::vector<Added> list;
    return list;
}

// A compiler to look for by its name, and with a version after it (g++-16), the newest first.
std::vector<std::string> named_so(const std::string& program) {
    std::vector<std::string> out{program};
    for (int v = 40; v >= 9; --v) out.push_back(program + "-" + std::to_string(v));
    return out;
}

constexpr std::string_view kLooked = "@@ ";  // (before each compiler found, in the script's answer)

}  // namespace

IrAdded::IrAdded(int order, IrAdapter ir) {
    std::vector<Added>& list = added();
    const auto at = std::ranges::upper_bound(list, order, {}, &Added::order);
    const IrAdapter& a = *list.insert(at, {order, std::make_unique<const IrAdapter>(std::move(ir))})->ir;
    TextReader r;
    r.lang = a.lang;
    r.name = a.name;
    r.styles = ink_captures();
    r.is_file = a.is_file;
    r.read = [read = a.read](std::string_view text) {
        IrReader out(text);
        read(text, out);
        return out.take();
    };
    text_reader_add(std::move(r));
}

const std::vector<const IrAdapter*>& ir_adapters() {
    static const std::vector<const IrAdapter*> list = [] {
        std::vector<const IrAdapter*> all;
        for (const Added& a : added()) all.push_back(a.ir.get());
        return all;
    }();
    return list;
}

const IrAdapter* ir_adapter(std::string_view lang) {
    for (const IrAdapter* a : ir_adapters())
        if (a->lang == lang) return a;
    return nullptr;
}

std::vector<IrChoice> ir_choices(bool trees) {
    std::vector<IrChoice> out;
    for (const IrAdapter* a : ir_adapters())
        if ((a->tree != nullptr) == trees)
            for (size_t f = 0; f < a->forms.size(); ++f) out.push_back({a, f});
    return out;
}

namespace {

// The command the adapters look for other compilers by: the file's own, whose
// name says its target (an xgcc in a build of GCC does not).
const std::vector<std::string>& theirs(const std::vector<std::string>& command, const OwnCompilers& own) { return own.was.empty() ? command : own.was; }

// (The file's own compiler first, then those in builds of your own, then those the adapters look for.)
std::vector<std::string> look_for(const std::vector<const IrAdapter*>& irs, const std::vector<std::string>& command, const OwnCompilers& own) {
    std::vector<std::string> out{"sh", "-c", "for c in \"$@\"; do command -v \"$c\" >/dev/null 2>&1 || continue; echo \"" + std::string(kLooked) + "$c\"; \"$c\" --version </dev/null 2>/dev/null | head -n 4; done", "sh"};
    if (!command.empty()) out.push_back(command[0]);
    for (const OwnCompiler& o : own.all)
        if (std::ranges::find(out, o.words[0]) == out.end()) out.push_back(o.words[0]);
    for (const IrAdapter* ir : irs)
        for (const std::vector<std::string>& c : ir->compilers(theirs(command, own)))
            for (std::string& n : named_so(c[0]))
                if (std::ranges::find(out, n) == out.end()) out.push_back(std::move(n));
    return out;
}

// Whether a compiler that was looked for is there and makes an IR.
bool can_make(const IrAdapter& ir, const std::string& program, std::string_view looked) {
    for (size_t at = 0; at < looked.size();) {
        const size_t nl = std::min(looked.find('\n', at), looked.size());
        const std::string_view l = looked.substr(at, nl - at);
        at = nl + 1;
        if (!l.starts_with(kLooked) || l.substr(kLooked.size()) != program) continue;
        size_t end = at;
        while (end < looked.size() && !looked.substr(end).starts_with(kLooked)) end = std::min(looked.find('\n', end), looked.size() - 1) + 1;
        return ir.makes(looked.substr(std::min(at, looked.size()), end - std::min(at, end)));
    }
    return false;
}

}  // namespace

std::vector<std::string> ir_look_command(const IrAdapter& ir, const std::vector<std::string>& command, const OwnCompilers& own) { return look_for({&ir}, command, own); }
std::vector<std::string> ir_look_command(const std::vector<const IrAdapter*>& irs, const std::vector<std::string>& command, const OwnCompilers& own) { return look_for(irs, command, own); }

std::vector<std::string> ir_look_command(const std::vector<std::string>& command, const OwnCompilers& own) {
    std::vector<const IrAdapter*> irs;
    for (const IrAdapter* a : ir_adapters())
        if (!a->tree) irs.push_back(a);
    return look_for(irs, command, own);
}

std::vector<std::string> ir_compiler(const IrAdapter& ir, const std::vector<std::string>& command, std::string_view looked, const OwnCompilers& own) {
    if (command.empty() || can_make(ir, command[0], looked)) return command;
    for (const OwnCompiler& o : own.all)
        if (can_make(ir, o.words[0], looked)) return own_command(o, theirs(command, own));
    for (const std::vector<std::string>& c : ir.compilers(theirs(command, own)))
        for (const std::string& n : named_so(c[0])) {
            if (!can_make(ir, n, looked)) continue;
            std::vector<std::string> words = c;
            words[0] = n;
            for (std::string& w : portable_options(theirs(command, own))) words.push_back(std::move(w));
            return words;
        }
    return {};
}

IrChoice ir_between(const std::vector<std::string>& command, std::string_view looked, const OwnCompilers& own) {
    IrChoice some;
    for (const IrAdapter* a : ir_adapters()) {
        if (a->tree || command.empty()) continue;
        if (can_make(*a, command[0], looked)) return {a, a->last_form};
        if (!some.ir && !ir_compiler(*a, command, looked, own).empty()) some = {a, a->last_form};
    }
    return some;
}

std::vector<std::string> ir_make_command(const IrChoice& what, const std::vector<std::string>& command, std::string_view looked, const std::vector<std::string>& extra, const OwnCompilers& own) {
    std::vector<std::string> words = ir_compiler(*what.ir, command, looked, own);
    if (words.empty()) return {};
    words = what.ir->command(std::move(words), what.form);
    words.insert(words.end(), extra.begin(), extra.end());  // (last, so that they win)
    return words;
}

}  // namespace blit
