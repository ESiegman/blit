// What a slice, a part-select or a concatenation in an HDL source stands
// for, in the hover (bitslice.hpp): its width, its place in the whole
// signal, the struct's or register's fields it covers, drawn. The design is
// read as for its clock domains (apphdlcdc.cpp), with the project's
// register maps (svreg.hpp) beside it, on a worker.
#include <memory>

#include "apphdl.hpp"
#include "bitslice.hpp"
#include "cdcsource.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "svreg.hpp"

namespace blit {

namespace {

constexpr u64 kMapsNs = 5'000'000'000;  // the project's register maps looked for no more often than this
constexpr u64 kMost = 4u << 20;         // (a netlist larger than this: no one reads its slices)

using Maps = std::vector<std::pair<std::string, RegMap>>;

// A register map as last read, and the file it was read from.
struct MapRead {
    i64 stamp = 0;
    std::shared_ptr<const RegMap> map;  // (null: it is none)
};

}  // namespace

struct HdlFeature::HdlBitsUi {
    std::map<std::string, MapRead> read;
    std::shared_ptr<const Maps> maps = std::make_shared<const Maps>();
    std::string root;
    u64 looked_ns = 0;
};

bool HdlFeature::hdl_bits_hover(u64 off, std::function<void(const std::vector<BitsLine>&)> then) {
    const Doc* d = docs_.front_doc();
    if (!d || d->loading || !hdl_source_name(d->ed.path) || d->ed.buf.size() > kMost || off >= d->ed.buf.size()) return false;
    const std::string path = full_path(d->ed.path);
    auto text = std::make_shared<const std::string>(d->ed.buf.text(0, d->ed.buf.size()));
    const HdlRead was = cdc_read();
    const bool there = bits_language(path).at(*text, static_cast<u32>(off), [&](const std::string& module, const std::string& name) {
        const auto m = was.ix ? was.ix->modules.find(module) : decltype(was.ix->modules.end()){};
        return !was.ix || m == was.ix->modules.end() || m->second.signals.contains(name);
    }).has_value();
    if (!there || !then) return there;
    if (!bits_) bits_ = std::make_shared<HdlBitsUi>();
    cdc_look(false, [this, path, text, off, then = std::move(then)] {
        HdlBitsUi& u = *bits_;
        const std::string* open = workspace_.open_folder();
        const std::string root = open && !is_remote(*open) ? *open : std::string();
        const bool look = u.root != root || now_ns() - u.looked_ns > kMapsNs;
        if (look) u.looked_ns = now_ns(), u.root = root;
        tasks_.job([this, path, text, off, then, root, look, design = cdc_read(), maps = u.maps, read = u.read](std::stop_token stop) mutable -> std::function<void()> {
            if (look) {
                std::map<std::string, MapRead> now;
                auto all = std::make_shared<Maps>();
                for (const std::string& f : root.empty() ? std::vector<std::string>() : files_under(root, {".rdl", ".xml", ".ipxact"}, 6, 4000)) {
                    if (stop.stop_requested()) return [] {};
                    MapRead m{file_stamp(f), nullptr};
                    if (const auto had = read.find(f); had != read.end() && had->second.stamp == m.stamp) {
                        m = had->second;
                    } else {
                        std::string s, why;
                        RegMap map;
                        const bool rdl = f.ends_with(".rdl");  // (an .xml: its first part says whether it is a register map's)
                        const bool ours = rdl || (fs_read(f, &s, 4096) && (s.find("ipxact") != std::string::npos || s.find("spirit") != std::string::npos));
                        if (ours && fs_read(f, &s, 16u << 20) && reg_read(f, s, &map, &why)) m.map = std::make_shared<const RegMap>(std::move(map));
                    }
                    if (m.map) all->push_back({f.substr(f.rfind('/') + 1), *m.map});
                    now.emplace(f, std::move(m));
                }
                read = std::move(now), maps = std::move(all);
            }
            const BitsDesign of{design.ix.get(), &design.files, design.now.get(), maps.get()};
            std::vector<BitsLine> lines = bits_hover(of, path, *text, static_cast<u32>(off));
            return [this, look, root, then = std::move(then), lines = std::move(lines), maps = std::move(maps), read = std::move(read)]() mutable {
                if (look && bits_->root == root) bits_->maps = std::move(maps), bits_->read = std::move(read);
                then(lines);
            };
        });
    });
    return true;
}

}  // namespace blit
