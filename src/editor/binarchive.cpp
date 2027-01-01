// Static libraries (`ar` archives: GNU's, BSD's and LLVM's, thin ones too)
// as the binary inspector's model (binfile.hpp): each member a part, its
// sections and symbols with the archive's, and each symbol a member needs
// with the member that gives it.
#include <charconv>
#include <unordered_map>

#include "binfile.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kMagic = "!<arch>\n", kThin = "!<thin>\n";

u64 decimal(std::string_view s) {
    u64 v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

}  // namespace

bool ar_is(std::string_view, std::string_view head) { return head.starts_with(kMagic) || head.starts_with(kThin); }

bool ar_read(const BinInput& in, BinFile* f, std::string* why) {
    const std::string_view b = *in.bytes;
    const bool thin = b.starts_with(kThin);
    f->format = "archive";
    f->kind = thin ? "static library, its members beside it (thin)" : "static library";
    std::string_view long_names;
    auto members = std::make_shared<std::vector<std::shared_ptr<BinFile>>>();
    std::vector<std::pair<std::shared_ptr<const BinFile>, u32>> objects;  // (those that refer to places, each with the number its first section has here)
    for (u64 at = kMagic.size(); at + 60 <= b.size();) {
        const std::string_view head = b.substr(static_cast<size_t>(at), 60);
        if (head.substr(58) != "`\n") return *why = "damaged at byte " + std::to_string(at) + ": no member starts there", false;
        u64 size = decimal(str_trim(head.substr(48, 10)));
        std::string name(str_trim_right(head.substr(0, 16)));
        u64 data = at + 60;
        const bool own = name == "/" || name == "//" || name == "/SYM64/";
        const u64 next = data + (thin && !own ? 0 : size + (size & 1));
        if (!(thin && !own) && size > b.size() - data) return *why = "its member " + name + " runs past the end of the file", false;
        f->extents.push_back({"members' headers", at, 60, ~0u});
        if (own || name.starts_with("__.SYMDEF")) f->extents.push_back({name == "//" ? "long names" : "index of symbols", data, size, ~0u});
        at = next;
        if (name == "//") long_names = b.substr(static_cast<size_t>(data), static_cast<size_t>(size));
        if (own) continue;
        if (name.starts_with("#1/")) {  // (BSD's: the name before the data)
            const u64 n = std::min(decimal(std::string_view(name).substr(3)), size);
            name = BinBytes{b}.text(data, n);
            f->extents.push_back({"members' headers", data, n, ~0u});
            data += n, size -= n;
        } else if (name.size() > 1 && name[0] == '/' && name[1] >= '0' && name[1] <= '9') {  // (GNU's: in the table of long ones)
            const u64 from = decimal(std::string_view(name).substr(1));
            const std::string_view r = from < long_names.size() ? long_names.substr(static_cast<size_t>(from)) : std::string_view();
            name = r.substr(0, std::min(r.find('\n'), r.size()));
        }
        if (name.size() > 1 && name.ends_with('/')) name.pop_back();
        if (name.starts_with("__.SYMDEF")) continue;
        BinPart p;
        p.name = name, p.offset = data, p.size = size;
        const u32 number = static_cast<u32>(f->parts.size());
        if (!thin) {
            const std::string_view bytes = b.substr(static_cast<size_t>(data), static_cast<size_t>(size));
            const BinFormat* const format = bin_format(name, bytes.substr(0, 4096));
            if (format && format->read != ar_read) {
                BinInput member;
                member.name = name;
                member.bytes = std::make_shared<const std::string>(bytes);
                auto m = std::make_shared<BinFile>();
                m->bytes = member.bytes;
                std::string no;
                if (format->read(member, m.get(), &no)) {
                    p.opens = true;
                    p.what = m->machine + (m->machine.empty() ? "" : " ") + m->kind;
                    if (f->machine.empty()) f->machine = m->machine, f->code = m->code, f->objdumps = m->objdumps, f->prefix = m->prefix;
                    const u32 first = static_cast<u32>(f->sections.size()), from = f->place(name);
                    for (BinSection s : m->sections) {
                        s.part = number;
                        s.offset += data;
                        f->sections.push_back(std::move(s));
                    }
                    for (BinExtent x : m->extents) {
                        x.offset += data, x.part = number;
                        f->extents.push_back(std::move(x));
                    }
                    for (BinSymbol s : m->symbols) {
                        if (s.section != ~0u) s.section += first;
                        s.source = f->place(m->places[s.needed ? 0 : s.source ? s.source : s.from]);
                        s.from = from;  // (one needed: who needs it, until what gives it is known)
                        f->symbols.push_back(s);
                    }
                    if (m->refs) objects.emplace_back(m, first);
                    members->push_back(std::move(m));
                } else {
                    p.what = no;
                }
            } else if (bytes.starts_with("BC\xC0\xDE") || bytes.starts_with("\xDE\xC0\x17\x0B")) {
                p.what = "LLVM bitcode";
            }
        }
        f->parts.push_back(std::move(p));
    }
    // What gives each symbol needed: another member, or none of them. Each
    // once, with who needs it.
    std::unordered_map<std::string_view, u32> gives;
    for (const BinSymbol& s : f->symbols)
        if (!s.needed && s.bind != BinSymbol::kLocal) gives.try_emplace(s.name, s.from);
    std::unordered_map<std::string_view, std::vector<u32>> who;
    std::vector<BinSymbol> kept;
    std::vector<size_t> needed;
    for (const BinSymbol& s : f->symbols) {
        if (s.needed) {
            std::vector<u32>& w = who[s.name];
            w.push_back(s.from);
            if (w.size() > 1) continue;
            needed.push_back(kept.size());
        }
        kept.push_back(s);
    }
    for (const size_t i : needed) {
        BinSymbol& s = kept[i];
        const std::vector<u32>& w = who[s.name];
        s.source = f->place(f->places[w[0]] + (w.size() > 1 ? " and " + std::to_string(w.size() - 1) + " more" : ""));
        const auto it = gives.find(s.name);
        s.from = it == gives.end() ? 0 : it->second;
    }
    f->symbols = std::move(kept);
    if (!objects.empty())
        f->refs = [objects = std::move(objects)] {
            std::vector<BinRef> out;
            for (const auto& [m, first] : objects)
                for (BinRef r : m->refs()) {
                    r.section += first;
                    if (r.target != ~0u) r.target += first;
                    out.push_back(r);
                }
            return out;
        };
    f->facts.push_back(std::to_string(f->parts.size()) + (f->parts.size() == 1 ? " member" : " members"));
    f->held = std::move(members);
    return true;
}

}  // namespace blit
