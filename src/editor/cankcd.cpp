// A KCD file (Kayak's CAN database, XML) read into what a DBC is read into
// (can.hpp): its nodes, and each Bus's messages with their signals, value
// labels and multiplexed groups.

#include <algorithm>
#include <cstdlib>
#include <map>

#include "can.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

struct KcdReader {
    std::map<std::string, std::string> nodes;  // id -> name
    std::vector<std::string>* errors;

    static double number(const XmlNode& n, const char* attr, double none) {
        const std::string v = n.attr(attr);
        return v.empty() ? none : std::strtod(v.c_str(), nullptr);
    }
    std::vector<std::string> named(const XmlNode* refs) const {
        std::vector<std::string> out;
        if (!refs) return out;
        for (const auto& r : refs->kids)
            if (const auto it = nodes.find(r->attr("id")); r->name == "NodeRef" && it != nodes.end()) out.push_back(it->second);
        return out;
    }

    // A <Signal>, or a <Multiplex> (a signal too). False: said in errors.
    bool signal(const XmlNode& n, const std::string& message, DbcSignal* s) {
        s->name = n.attr("name");
        const std::string at = n.attr("offset"), len = n.attr("length");
        const long offset = std::strtol(at.c_str(), nullptr, 10), length = len.empty() ? 1 : std::strtol(len.c_str(), nullptr, 10);
        if (s->name.empty() || at.empty() || offset < 0 || offset >= 1 << 16 || length < 1 || length > 64) {
            errors->push_back(message + "." + (s->name.empty() ? std::string("?") : s->name) + ": no offset, or a length that is not 1 to 64 bits");
            return false;
        }
        s->length = static_cast<u32>(length);
        s->intel = n.attr("endianess") != "big";  // (the format's own spelling)
        // A big-endian one's offset counts from each byte's top bit, and is its highest.
        s->start = static_cast<u32>(s->intel ? offset : offset / 8 * 8 + (7 - offset % 8));
        if (const XmlNode* v = n.kid("Value")) {
            const std::string type = v->attr("type");
            s->is_signed = type == "signed";
            s->real = (type == "single" && length == 32) || (type == "double" && length == 64);
            s->factor = number(*v, "slope", 1), s->offset = number(*v, "intercept", 0);
            s->min = number(*v, "min", 0), s->max = number(*v, "max", 0);
            s->unit = v->attr("unit");
        }
        if (const XmlNode* labels = n.kid("LabelSet"))
            for (const auto& l : labels->kids) {
                if (l->name == "Label") {
                    s->values[std::strtoll(l->attr("value").c_str(), nullptr, 10)] = l->attr("name");
                } else if (l->name == "LabelGroup") {
                    const i64 from = std::strtoll(l->attr("from").c_str(), nullptr, 10), to = std::strtoll(l->attr("to").c_str(), nullptr, 10);
                    constexpr i64 kMost = 4096;  // (of a group: a name for each value)
                    for (i64 k = 0; k < kMost && from <= to && k <= to - from; ++k) s->values.try_emplace(from + k, l->attr("name"));
                }
            }
        s->receivers = named(n.kid("Consumer"));
        return true;
    }

    void message(const XmlNode& n, Dbc* dbc) {
        DbcMessage m;
        m.name = n.attr("name");
        const std::string id = n.attr("id");
        char* end = nullptr;
        const unsigned long long raw = std::strtoull(id.c_str(), &end, 0);
        m.extended = n.attr("format") == "extended";
        if (id.empty() || *end || raw > (m.extended ? 0x1FFFFFFFu : 0x7FFu)) {
            errors->push_back("message " + m.name + ": not an id: \"" + id + "\"");
            return;
        }
        m.id = static_cast<u32>(raw);
        if (const std::vector<std::string> from = named(n.kid("Producer")); !from.empty()) m.sender = from.front();
        for (const auto& k : n.kids) {
            DbcSignal s;
            if (k->name == "Signal") {
                if (signal(*k, m.name, &s)) m.signals.push_back(std::move(s));
            } else if (k->name == "Multiplex") {
                if (!signal(*k, m.name, &s)) continue;
                s.multiplexer = true;
                const std::string by = s.name;
                m.signals.push_back(std::move(s));
                for (const auto& g : k->kids) {
                    if (g->name != "MuxGroup") continue;
                    for (const auto& in : g->kids) {
                        DbcSignal one;
                        if (in->name != "Signal" || !signal(*in, m.name, &one)) continue;
                        one.mux = std::atoi(g->attr("count").c_str()), one.mux_by = by;
                        m.signals.push_back(std::move(one));
                    }
                }
            }
        }
        // ("auto", or none said: as long as its signals need.)
        m.length = static_cast<u32>(std::max(0, std::atoi(n.attr("length").c_str())));
        if (!m.length)
            for (const DbcSignal& s : m.signals)
                for (const u32 b : can_signal_bits(s)) m.length = std::max(m.length, b / 8 + 1);
        dbc->messages.push_back(std::move(m));
    }
};

}  // namespace

std::vector<CanNetwork> kcd_read(std::string_view text, std::vector<std::string>* errors) {
    std::vector<CanNetwork> out;
    const std::unique_ptr<XmlNode> root = xml_parse(text);
    const XmlNode* net = root->kid("NetworkDefinition");
    if (!net) {
        errors->push_back("not a KCD file: it has no NetworkDefinition");
        return out;
    }
    KcdReader r{{}, errors};
    for (const auto& n : net->kids)
        if (n->name == "Node") r.nodes[n->attr("id")] = n->attr("name");
    for (const auto& b : net->kids) {
        if (b->name != "Bus") continue;
        CanNetwork& to = out.emplace_back();
        to.name = b->attr("name");
        for (const auto& m : b->kids)
            if (m->name == "Message") r.message(*m, &to.dbc);
        to.dbc.index();
    }
    if (out.empty()) errors->push_back("it has no Bus");
    return out;
}

}  // namespace blit
