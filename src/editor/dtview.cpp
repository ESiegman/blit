#include "dtview.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr u8 kPlain = 0, kAccent = 3, kQuiet = 4, kFault = 5;
constexpr size_t kPlaceAt = 64;  // (the column the places start at)

size_t cells_of(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}
std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

class Text {
public:
    Text(ChipText* out, std::vector<DtRow>* rows, const DtTree& t) : out_(*out), rows_(*rows), t_(t), names_(dt_file_names(t)) {}
    ChipText& out() { return out_; }
    void put(std::string_view s, u8 st = kPlain) { out_.put(s, st); }
    void end(DtRow row = {}) {
        out_.end();
        rows_.push_back(std::move(row));
    }
    void line(std::string_view s, u8 st = kPlain, DtRow row = {}) {
        put(s, st);
        end(std::move(row));
    }
    std::string place(const DtPlace& p) const { return p.there() ? names_[static_cast<size_t>(p.file)] + ":" + std::to_string(p.line) : std::string(); }
    const std::string& name(size_t file) const { return names_[file]; }

    void head(const DtHead& h, const char* what) {
        line(std::string(what) + ": " + h.name, kAccent);
        if (t_.layers.size() > 1) {
            std::string over;
            for (size_t i = 1; i < t_.layers.size(); ++i) over += (i > 1 ? ", " : "") + layer(i);
            line(layer(0) + ", with " + counted(t_.layers.size() - 1, "file", "files") + " laid over it: " + over + " (" + std::to_string(t_.files.size()) + " files in all)");
        } else if (!t_.files.empty()) {
            line(layer(0) + (t_.files.size() > 1 ? " (" + std::to_string(t_.files.size()) + " files in all)" : ""));
        } else {
            line("Compiled: which file set what is not in it");
        }
        for (const std::string& n : h.notes) line(n);
    }
    std::string layer(size_t i) const {
        const auto f = std::ranges::find(t_.files, t_.layers[i]);
        return f == t_.files.end() ? std::string(path_base(t_.layers[i])) : names_[static_cast<size_t>(f - t_.files.begin())];
    }

private:
    ChipText& out_;
    std::vector<DtRow>& rows_;
    const DtTree& t_;
    std::vector<std::string> names_;
};

class TreeText {
public:
    TreeText(Text& x, const DtTree& t, const DtShow& show) : x_(x), t_(t), show_(show) {}

    void node(int n, size_t deep) {
        const DtNode& d = t_.nodes[static_cast<size_t>(n)];
        if (n && !shown(n)) return;
        const std::string in(4 * deep, ' ');
        if (d.gone) {
            x_.put(in + "/delete-node/ " + d.name + ";", d.at.layer > 0 ? kAccent : kQuiet);
            places({d.at});
            x_.end({d.at, {}, n, {}});
            return;
        }
        const bool on = t_.on(n);
        const u8 plain = on ? kPlain : kQuiet;
        std::string open = in;
        for (const std::string& l : d.labels) open += l + ": ";
        open += (n ? d.name : std::string("/")) + " {";
        const auto laid = std::ranges::find_if(d.also, [](const DtPlace& p) { return p.layer > 0; });
        const bool ours = d.at.layer > 0;
        x_.put(open, ours ? kAccent : plain);
        std::vector<DtPlace> at = {d.at};
        if (!ours)
            for (const DtPlace& p : d.also)
                if (p.layer > 0) at.push_back(p);
        if (at.size() == 1 && !d.also.empty()) at.push_back(d.also.back());
        places(at);
        x_.end({!ours && laid != d.also.end() ? *laid : d.at, d.at, n, {}});
        for (const DtProp& p : d.props)
            if (!show_.overlays || p.at.layer > 0) property(p, n, in + "    ", on);
        for (const int c : d.children) node(c, deep + 1);
        x_.line(in + "};", plain, {d.at, {}, n, {}});
    }

private:
    bool shown(int n) const {
        const DtNode& d = t_.nodes[static_cast<size_t>(n)];
        if (show_.on && !d.gone && !t_.on(n)) return false;
        if (!show_.overlays || d.at.layer > 0) return true;
        if (d.gone) return false;
        return std::ranges::any_of(d.props, [](const DtProp& p) { return p.at.layer > 0; }) || std::ranges::any_of(d.children, [&](int c) { return shown(c); });
    }
    void places(const std::vector<DtPlace>& at) {
        std::string s;
        for (const DtPlace& p : at)
            if (const std::string w = x_.place(p); !w.empty()) s += (s.empty() ? "" : ", ") + w;
        if (s.empty()) return;
        x_.put("  ");
        x_.out().to(kPlaceAt);
        x_.put(s, kQuiet);
    }
    void property(const DtProp& p, int n, const std::string& in, bool on) {
        const DtPlace before = p.before.empty() ? DtPlace{} : p.before.front().at;
        const DtRow row{p.at, before, n, p.name};
        const u8 st = p.at.layer > 0 ? kAccent : on || p.name == "status" ? kPlain : kQuiet;
        std::vector<std::string> parts = dt_parts(p.values);
        std::string line = in + (p.gone ? "/delete-property/ " : "") + p.name + (parts.empty() || p.gone ? "" : " = ");
        const std::string under(cells_of(line), ' ');
        size_t wide = cells_of(line);
        for (const std::string& s : parts) wide += cells_of(s) + 2;
        if (p.gone) parts.clear();
        const bool rows = parts.size() > 1 && wide > 90;
        for (size_t i = 0; i < parts.size(); ++i) {
            line += parts[i] + (i + 1 < parts.size() ? rows ? "," : ", " : "");
            if (!rows || i + 1 == parts.size()) continue;
            x_.put(line, st);
            if (!i) places({p.at}), was(p);
            x_.end(row);
            line = under;
        }
        x_.put(line + ";", st);
        if (!rows) places({p.at}), was(p);
        x_.end(row);
    }
    // What it was, the latest first.
    void was(const DtProp& p) {
        size_t n = 0;
        for (const DtProp::Before& b : p.before) {
            if (n++ == 3) {
                x_.put(", and " + std::to_string(p.before.size() - 3) + " more", kQuiet);
                break;
            }
            std::string v = b.gone ? "deleted" : b.values.empty() ? "set" : dt_text(b.values);
            if (cells_of(v) > 60) v = v.substr(0, v.find(' ', 40)) + "\xE2\x80\xA6";
            const std::string at = x_.place(b.at);
            x_.put((n == 1 ? "  was " : ", before that ") + v + (at.empty() ? "" : " (" + at + ")"), kQuiet);
        }
    }

    Text& x_;
    const DtTree& t_;
    const DtShow& show_;
};

}  // namespace

std::vector<std::string> dt_file_names(const DtTree& t) {
    std::map<std::string, size_t, std::less<>> count;
    for (const std::string& f : t.files) ++count[std::string(path_base(f))];
    std::vector<std::string> out;
    for (const std::string& f : t.files) {
        std::string n(path_base(f));
        if (count[n] > 1) n = std::string(path_base(path_dir(f))) + "/" + n;
        out.push_back(std::move(n));
    }
    return out;
}

i64 dt_row_at(const std::vector<DtRow>& rows, int file, u32 line) {
    i64 best = -1;
    u32 at = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const DtPlace& p = rows[i].at;
        if (p.file != file || p.line > line || p.line < at || (p.line == at && best >= 0)) continue;
        at = p.line, best = static_cast<i64>(i);
    }
    return best;
}

void dt_tree_text(ChipText* out, std::vector<DtRow>* rows, const DtTree& t, const DtHead& head, const DtShow& show) {
    Text x(out, rows, t);
    x.head(head, "Devicetree");
    if (head.clashes) x.line(counted(head.clashes, "pin is", "pins are") + " used twice: p shows them", kFault);
    if (!t.files.empty()) x.line("Enter goes to the line that set it, b to what it was before", kQuiet);
    x.line(std::string("o ") + (show.overlays ? "shows all of it" : "only what is laid over the board") + ", e " + (show.on ? "the devices that are off too" : "only the devices that are on") + ", l lays an overlay over it, p the pins", kQuiet);
    x.end();
    if (!t.problems.empty()) {
        for (const DtProblem& p : t.problems) x.line((p.at.there() ? x.place(p.at) + ": " : "") + p.message, kFault, {p.at, {}, -1, {}});
        x.end();
    }
    if (show.overlays && t.layers.size() < 2) x.line("Nothing is laid over the board: l lays an overlay over it"), x.end();
    TreeText(x, t, show).node(0, 0);
}

void dt_pins_text(ChipText* out, std::vector<DtRow>* rows, const DtTree& t, const DtPins& pins, const DtTree* before_tree, const DtPins* before, const DtBoard* board, const DtHead& head) {
    Text x(out, rows, t);
    x.head(head, "Devicetree pins");
    if (board) x.line(board->ref.empty() ? board->schematic + ": " + board->why : "Against " + board->schematic + ", where the chip is " + board->ref + (board->value.empty() ? "" : " (" + board->value + ")"), board->ref.empty() ? kFault : kPlain);
    if (!t.files.empty()) x.line("Enter goes to the line that sets a pin, a puts it on another one, b goes to the line of the device that takes it", kQuiet);
    x.line(std::string("t shows the device in the tree, l lays an overlay over it, ") + (board ? "s leaves the schematic out" : "s holds the pins against the schematic (KiCad)"), kQuiet);
    x.end();

    if (!pins.clashes.empty()) {
        x.line("Used twice", kAccent);
        for (const DtClash& c : pins.clashes) {
            const DtPinUse& u = pins.uses[c.second];
            x.put("  " + c.message + (c.shared ? ": meant?" : ""), c.shared ? kPlain : kFault);
            x.put("  " + x.place(c.at), kQuiet);
            x.end({c.at, pins.uses[c.first].pin, u.node, {}, static_cast<int>(c.second)});
        }
        x.end();
    }

    // What each device's signals were on before the overlays, by the device's path and the signal.
    std::map<std::pair<std::string, std::string>, std::vector<std::string>> was;  // (more than one, where the tree does not say them apart)
    std::map<std::string, std::string> had;  // (each pin, and who had it)
    if (before && before_tree)
        for (const DtPinUse& u : before->uses) {
            was[{before_tree->path(u.node), u.signal + "\n" + (u.mux ? "" : u.by)}].push_back(u.name);
            had.emplace(u.key, before_tree->title(u.node) + (u.signal.empty() ? "" : " " + u.signal));
        }
    const auto moved = [&](const DtPinUse& u) {
        const auto it = was.find({t.path(u.node), u.signal + "\n" + (u.mux ? "" : u.by)});
        std::string all;
        if (it == was.end()) return all;
        for (const std::string& w : it->second) {
            if (dt_pin_key(w) == dt_pin_key(u.name)) return std::string();
            all += (all.empty() ? "" : " or ") + w;
        }
        return all;
    };

    struct Cells {
        std::string pin, who, what, by, wire;
    };
    std::vector<Cells> table;
    std::set<size_t> twice;
    for (const DtClash& c : pins.clashes)
        if (!c.shared) twice.insert(c.first), twice.insert(c.second);
    for (size_t i = 0; i < pins.uses.size(); ++i) {
        const DtPinUse& u = pins.uses[i];
        Cells c{u.name, t.title(u.node), u.signal.empty() || u.signal == u.name || u.signal == t.title(u.node) ? std::string() : u.signal, u.by + (u.state.empty() ? "" : " (" + u.state + ")"), {}};
        if (u.mux && u.gpio && c.what.empty()) c.what = "GPIO";
        if (const std::string m = moved(u); !m.empty()) c.what += (c.what.empty() ? "" : ", ") + std::string("was ") + m;
        if (board && !board->ref.empty()) {
            const DtWire& w = board->uses[i];
            c.wire = w.net;
            std::string to;
            for (size_t k = 0; k < std::min<size_t>(w.to.size(), 2); ++k) to += (k ? ", " : "") + w.to[k];
            if (w.to.size() > 2) to += ", " + std::to_string(w.to.size() - 2) + " more";
            if (!to.empty()) c.wire += (c.wire.empty() ? "to " : ": ") + to;
        }
        table.push_back(std::move(c));
    }
    const auto wide = [&](std::string Cells::* what, std::string_view title) {
        size_t w = cells_of(title);
        for (const Cells& c : table) w = std::max(w, std::min<size_t>(cells_of(c.*what), 40));
        return w + 2;
    };
    const size_t pin = 2, who = pin + wide(&Cells::pin, "Pin"), what = who + wide(&Cells::who, "Device"), by = what + wide(&Cells::what, "For"), at = by + wide(&Cells::by, "Taken by");
    size_t far = cells_of("Set at");
    for (const DtPinUse& u : pins.uses) far = std::max(far, cells_of(x.place(u.pin)));
    const size_t net = at + (t.files.empty() ? 0 : far + 2);
    const auto row = [&](const Cells& c, const std::string& place, u8 st, u8 quiet) {
        const std::pair<size_t, const std::string*> all[] = {{pin, &c.pin}, {who, &c.who}, {what, &c.what}, {by, &c.by}, {at, &place}, {net, &c.wire}};
        for (const auto& [col, s] : all) {
            if (s->empty()) continue;
            if (x.out().cells() + 1 > col && x.out().cells()) x.put("  ");
            x.out().to(col);
            x.put(*s, s == &place || s == &c.by ? quiet : st);
        }
    };
    if (table.empty()) {
        x.line(pins.unread.empty() ? "No device that is on takes a pin" : "No pin of it can be read");
    } else {
        row({"Pin", "Device", "For", "Taken by", board && !board->ref.empty() ? "In the schematic" : ""}, t.files.empty() ? "" : "Set at", kAccent, kAccent);
        x.end();
    }
    for (size_t i = 0; i < table.size(); ++i) {
        const DtPinUse& u = pins.uses[i];
        const DtWire* const w = board && !board->ref.empty() ? &board->uses[i] : nullptr;
        // (One pin's name once.)
        if (i && pins.uses[i - 1].key == u.key) table[i].pin.clear();
        row(table[i], x.place(u.pin), twice.contains(i) ? kFault : std::max({u.pin.layer, u.taken.layer, u.on.layer}) > 0 ? kAccent : kPlain, kQuiet);
        if (w && !w->note.empty()) x.put("  " + w->note, w->severity == 2 ? kFault : kQuiet);
        x.end({u.pin, u.taken, u.node, {}, static_cast<int>(i)});
    }

    std::vector<std::string> left;
    for (const auto& [key, whose] : had)
        if (std::ranges::find(pins.uses, key, &DtPinUse::key) == pins.uses.end())
            if (const auto u = std::ranges::find(before->uses, key, &DtPinUse::key); u != before->uses.end()) left.push_back(u->name + " (was " + whose + "'s)");
    if (!left.empty()) {
        std::ranges::sort(left, dt_name_less);
        std::string all;
        for (const std::string& l : left) all += (all.empty() ? "" : ", ") + l;
        x.end();
        x.line("Free since the overlays: " + all);
    }
    if (!pins.unread.empty()) {
        x.end();
        x.line("Pins no description says how to read (.blit/pins.json may have one):", kAccent);
        for (const std::string& u : pins.unread) x.line("  " + u);
    }
    if (board && !board->free.empty()) {
        x.end();
        x.line("Wired in the schematic, and given to no device that is on", kAccent);
        size_t widest = 0;
        for (const DtBoard::Free& f : board->free) widest = std::max(widest, cells_of(f.pin));
        for (const DtBoard::Free& f : board->free) {
            std::string to;
            for (size_t k = 0; k < std::min<size_t>(f.wire.to.size(), 3); ++k) to += (k ? ", " : "") + f.wire.to[k];
            x.put("  " + f.pin);
            x.out().to(widest + 4);
            x.put((f.wire.net.empty() ? "" : f.wire.net + ": ") + to), x.end();
        }
    }
}

}  // namespace blit
