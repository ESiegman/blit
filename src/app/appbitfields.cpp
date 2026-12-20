// "Show the bit fields of the number at the cursor" (bitfields.hpp): the
// number split into the fields of what it is written to, a peripheral
// register's from the board's SVD (C, C++), or a packed struct's from its
// typedef (SystemVerilog); a field chosen is changed (a bit flipped, a
// named value or a number for a wider one) and the number written again
// as it was, and the list shown again for the next.
#include <filesystem>
#include <memory>

#include "appbitfields.hpp"
#include "bitfields.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "svd.hpp"

namespace blit {

namespace {

bool verilog_path(const std::string& p) { return p.ends_with(".v") || p.ends_with(".sv") || p.ends_with(".svh") || p.ends_with(".vh"); }

// The board's SVD when no session has one: its run configuration's board.svd, read once while it is the same file.
struct SvdCache {
    std::string path;
    i64 when = 0;
    std::shared_ptr<Svd> svd;
};
SvdCache g_svd;

}  // namespace

void BitFieldsFeature::show() {
    Doc& d = *docs_.front_doc();
    if (d.read_only || d.ed.path.empty()) return status_.notify("Bit fields: open the source with the number in it");
    const u64 cur = d.ed.cursor(), line = d.ed.buf.line_of(cur), start = d.ed.buf.line_start(line);
    const u64 next = d.ed.buf.line_start(line + 1);
    std::string text = d.ed.buf.text(start, next - start);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    const bool verilog = verilog_path(d.ed.path);
    Literal lit;
    if (!literal_at(text, static_cast<size_t>(cur - start), verilog, &lit)) return status_.notify("Bit fields: the cursor is on no number");
    const std::string before = text.substr(0, lit.begin);
    std::vector<BitField> fields;
    std::string what;
    u32 size = 0;
    if (verilog) {
        const std::string type = verilog_target(before);
        if (type.empty()) return status_.notify("Bit fields: no packed struct type here (NAME_t x = ..., localparam NAME_t X = ..., NAME_t'(...))");
        std::vector<PackedStruct> all = packed_structs(d.ed.buf.text(0, d.ed.buf.size()));
        for (const Doc* o : docs_.open_docs())  // (and those of the other SystemVerilog files open, a package's)
            if (o != &d && verilog_path(o->ed.path))
                for (PackedStruct& s : packed_structs(o->ed.buf.text(0, o->ed.buf.size()))) all.push_back(std::move(s));
        const auto it = std::ranges::find(all, type, &PackedStruct::name);
        if (it == all.end()) return status_.notify("Bit fields: " + type + " is no packed struct declared in the SystemVerilog files open (with widths in numbers)");
        fields = it->fields;
        size = it->width;
        what = type;
    } else {
        std::string periph, reg, why;
        if (!c_register_target(before, &periph, &reg)) return status_.notify("Bit fields: not written to a peripheral's register here (PERIPH->REG = ..., WRITE_REG(PERIPH->REG, ...))");
        const Svd* svd = debug_.svd();
        if (!svd && !workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { show(); });  // (the folder's run configurations read first)
        if (!svd) {
            const BuildTask* c = build_.run_config();
            if (!c || c->board.svd.empty()) return status_.notify("Bit fields: the run configuration names no SVD (board.svd) for " + periph + "->" + reg);
            const std::string root = workspace_.build_root();
            const std::string path = c->board.svd[0] == '/' ? c->board.svd : root + "/" + c->board.svd;
            std::error_code ec;
            const i64 when = static_cast<i64>(std::filesystem::last_write_time(path, ec).time_since_epoch().count());
            if (g_svd.path != path || g_svd.when != when || !g_svd.svd) {
                std::string xml;
                auto s = std::make_shared<Svd>();
                if (!fs_read_whole(path, &xml, &why, 128u << 20, std::stop_token()) || !svd_read(xml, s.get(), &why)) return status_.notify("Bit fields: " + path + ": " + why, 1);
                g_svd = {path, when, std::move(s)};
            }
            svd = g_svd.svd.get();
        }
        if (!svd_fields(*svd, periph, reg, &fields, &size, &why)) return status_.notify("Bit fields: " + why);
        what = periph + "->" + reg;
    }
    const std::string title = what + " = " + literal_text(lit, lit.value) + " (" + std::to_string(size) + " bits): choose a field to change it";
    const u64 doc = d.id, at = start + lit.begin;
    auto write = [this, doc, at, lit](u64 value) {
        Doc* t = docs_.find_doc(doc);
        if (!t) return;
        const std::string now = literal_text(lit, value);
        t->ed.replace(at, at + (lit.end - lit.begin), now);
        t->ed.move_to(at, false);
        status_.redraw();
        show();  // (the list again, for the next field)
    };
    status_.choose(title, field_rows(fields, lit.value), [this, fields, lit, write](int i) {
        if (i < 0 || static_cast<size_t>(i) >= fields.size()) return;
        const BitField& f = fields[static_cast<size_t>(i)];
        const u64 was = f.get(lit.value);
        if (f.width == 1 && f.values.empty()) return write(f.put(lit.value, was ^ 1));
        if (!f.values.empty()) {
            std::vector<std::string> names;
            for (const auto& [n, v] : f.values) names.push_back(n + " = " + std::to_string(v) + (v == was ? " (as it is)" : ""));
            return status_.choose(f.name + " (" + std::to_string(f.width) + " bits)", std::move(names), [f, lit, write](int k) {
                if (k >= 0 && static_cast<size_t>(k) < f.values.size()) write(f.put(lit.value, f.values[static_cast<size_t>(k)].second));
            });
        }
        char now[32];
        std::snprintf(now, sizeof now, "0x%llX", static_cast<unsigned long long>(was));
        status_.ask(f.name + " (" + std::to_string(f.width) + " bits): its new value", now, [this, f, lit, write](const std::string& typed) {
            Literal n;
            const bool v = !typed.empty() && (literal_at(typed, 0, false, &n) || literal_at(typed, 0, true, &n));
            if (!v || n.end != typed.size()) return status_.notify("Bit fields: " + typed + " is no number");
            if (f.width < 64 && n.value >> f.width) return status_.notify("Bit fields: " + typed + " does not fit in " + std::to_string(f.width) + " bits");
            write(f.put(lit.value, n.value));
        });
    });
}

}  // namespace blit
