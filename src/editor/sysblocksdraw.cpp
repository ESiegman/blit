// A system of blocks (sysblocks.hpp) drawn: every size and place in whole
// cells of a grid, from the text alone (not from the font: the same text is
// the same drawing everywhere), blocks with no place laid out in layers
// (diagram_layered), wires routed along the grid around the blocks (a
// shortest path that would rather not turn, cross or run along another
// wire; wires of one net share their way), and the ends that do not go
// together marked where the wire runs.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>
#include <queue>

#include "diagram.hpp"
#include "sysblocks.hpp"

namespace blit {

namespace {

constexpr float kCell = 0.75f;   // a cell, in ems
constexpr float kSmall = 0.85f;  // a type's and a name's size under a label
constexpr int kRow = 2;          // cells a port takes
constexpr int kApart = 2;        // cells kept clear between blocks
constexpr size_t kMostStates = 1'600'000;  // (a canvas too large to route: its wires straight)

// How wide text is, about, in ems: as a proportional face's letters are, in
// five widths. (Drawn, it is made to fit what this gives it.)
float ems(std::string_view s) {
    float w = 0;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if ((c & 0xC0) == 0x80) continue;
        if (c >= 0xE0) w += 1.0f;
        else if (c == 'i' || c == 'j' || c == 'l' || c == '.' || c == ',' || c == '\'' || c == '|' || c == ':' || c == '!' || c == 'I') w += 0.32f;
        else if (c == ' ' || c == 't' || c == 'f' || c == 'r' || c == '[' || c == ']' || c == '(' || c == ')' || c == '-' || c == '/') w += 0.42f;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W' || c == '@') w += 0.95f;
        else if (c >= 'A' && c <= 'Z') w += 0.72f;
        else w += 0.6f;
    }
    return w;
}

int cells(float em) { return static_cast<int>(std::ceil(em / kCell)); }

int header(const SysBlock& b) { return b.label.empty() || b.label == b.name ? 3 : 4; }

// What is said beside a port's name: its type, and a slave's address.
std::string beside(const SysPort& p) { return p.type + (p.at.empty() ? "" : (p.type.empty() ? "at " : " at ") + p.at); }

float port_ems(const SysPort& p) {
    const std::string s = beside(p);
    return ems(p.name) + (s.empty() ? 0 : 0.5f + kSmall * ems(s));
}

// Which side each port of a block is on.
std::vector<bool> sides(const SysDesign& d, size_t block) {
    const std::vector<SysPort>& ports = d.blocks[block].ports;
    std::vector<bool> right(ports.size());
    for (size_t k = 0; k < ports.size(); ++k) {
        right[k] = ports[k].dir != SysDir::kIn;
        if (ports[k].dir != SysDir::kIo) continue;
        bool from = false, to = false;
        const SysEnd me{static_cast<int>(block), static_cast<int>(k)};
        for (const SysWire& w : d.wires) from = from || w.from == me, to = to || w.to == me;
        right[k] = from || !to;
    }
    return right;
}

SysBox size_of(const SysBlock& b, const std::vector<bool>& right) {
    std::vector<float> left, rights;
    for (size_t k = 0; k < b.ports.size(); ++k) (right[k] ? rights : left).push_back(port_ems(b.ports[k]));
    const size_t rows = std::max(left.size(), rights.size());
    int w = std::max(10, cells(1.08f * ems(b.label.empty() ? b.name : b.label)) + 3);  // (it is bold)
    if (header(b) == 4) w = std::max(w, cells(kSmall * ems(b.name)) + 3);
    for (size_t k = 0; k < rows; ++k) w = std::max(w, (k < left.size() ? cells(left[k]) : 0) + (k < rights.size() ? cells(rights[k]) : 0) + 2 + (k < left.size() && k < rights.size() ? 2 : 0));
    return {b.x, b.y, w, header(b) + kRow * static_cast<int>(rows)};
}

bool over(const SysBox& a, int x, int y, int w, int h, int apart) { return x < a.x + a.w + apart && a.x < x + w + apart && y < a.y + a.h + apart && a.y < y + h + apart; }

}  // namespace

SysBox sys_box_size(const SysBlock& b, const SysDesign&) {
    std::vector<bool> right(b.ports.size());
    for (size_t k = 0; k < b.ports.size(); ++k) right[k] = b.ports[k].dir != SysDir::kIn;
    return size_of(b, right);
}

void sys_place(SysDesign* d, bool all) {
    std::vector<size_t> loose;  // the blocks to place
    std::vector<int> nth(d->blocks.size(), -1);
    int x0 = 0, y0 = 0;
    bool placed = false;
    std::vector<SysBox> size(d->blocks.size());
    for (size_t k = 0; k < d->blocks.size(); ++k) {
        size[k] = size_of(d->blocks[k], sides(*d, k));
        if (all || !d->blocks[k].placed) {
            nth[k] = static_cast<int>(loose.size());
            loose.push_back(k);
            continue;
        }
        x0 = placed ? std::min(x0, size[k].x) : size[k].x;
        y0 = placed ? std::max(y0, size[k].y + size[k].h) : size[k].y + size[k].h;
        placed = true;
    }
    if (loose.empty()) return;
    if (placed) y0 += 2 * kApart;
    static const DiagramFont none;  // (no words are measured)
    DiagramStyle st;
    st.font = &none;
    st.size = 16;
    constexpr float kPoints = 12;  // (a cell, at that size)
    LayeredGraph g;
    g.dir = 'R';
    g.sep = 1.6f;
    for (const size_t k : loose) {
        LayeredGraph::Node n;
        n.id = d->blocks[k].name;
        n.w = static_cast<float>(size[k].w) * kPoints, n.h = static_cast<float>(size[k].h) * kPoints;
        g.nodes.push_back(std::move(n));
    }
    std::vector<std::pair<int, int>> done;
    for (const SysWire& w : d->wires) {
        const std::pair<int, int> e{nth[static_cast<size_t>(w.from.block)], nth[static_cast<size_t>(w.to.block)]};
        if (e.first < 0 || e.second < 0 || e.first == e.second || std::ranges::find(done, e) != done.end()) continue;
        done.push_back(e);
        LayeredGraph::Edge le;
        le.from = e.first, le.to = e.second;
        g.edges.push_back(std::move(le));
    }
    std::string err;
    if (loose.size() <= 400 && diagram_layered(&g, st, &err)) {
        std::vector<std::pair<int, int>> at;
        for (const LayeredGraph::Node& n : g.nodes) at.emplace_back(static_cast<int>(std::lround((n.x - n.w / 2) / kPoints)), static_cast<int>(std::lround((n.y - n.h / 2) / kPoints)));
        int lx = at[0].first, ly = at[0].second;
        for (const auto& [x, y] : at) lx = std::min(lx, x), ly = std::min(ly, y);
        for (size_t k = 0; k < loose.size(); ++k) d->blocks[loose[k]].x = x0 + at[k].first - lx, d->blocks[loose[k]].y = y0 + at[k].second - ly;
        return;
    }
    // (Too many to lay out: in rows.)
    int x = x0, y = y0, tall = 0;
    for (size_t k = 0; k < loose.size(); ++k) {
        SysBlock& b = d->blocks[loose[k]];
        if (k % 16 == 0 && k) x = x0, y += tall + 2 * kApart, tall = 0;
        b.x = x, b.y = y;
        x += size[loose[k]].w + 4 * kApart, tall = std::max(tall, size[loose[k]].h);
    }
}

std::pair<int, int> sys_free(const SysPlan& p, int x, int y, int w, int h) {
    for (bool moved = true; moved;) {
        moved = false;
        for (const SysBox& b : p.boxes)
            if (over(b, x, y, w, h, kApart)) y = b.y + b.h + kApart, moved = true;
    }
    return {x, y};
}

SysEnd sys_at(const SysPlan& p, float x, float y) {
    for (size_t k = p.boxes.size(); k-- > 0;) {  // (the last drawn is on top)
        const SysBox& b = p.boxes[k];
        const auto bx = static_cast<float>(b.x), by = static_cast<float>(b.y), bw = static_cast<float>(b.w), bh = static_cast<float>(b.h);
        if (x < bx - 1 || x > bx + bw + 1 || y < by || y > by + bh) continue;
        for (size_t i = 0; i < p.pins[k].size(); ++i) {
            const SysPin& pin = p.pins[k][i];
            if (std::abs(y - static_cast<float>(pin.y)) <= 1 && pin.right == (x > bx + bw / 2)) return {static_cast<int>(k), static_cast<int>(i)};
        }
        if (x >= bx && x <= bx + bw) return {static_cast<int>(k), -1};
    }
    return {};
}

int sys_toward(const SysPlan& p, int from, int dx, int dy) {
    if (from < 0 || static_cast<size_t>(from) >= p.boxes.size()) return -1;
    auto middle = [](const SysBox& b) { return std::pair{2 * b.x + b.w, 2 * b.y + b.h}; };
    const auto [fx, fy] = middle(p.boxes[static_cast<size_t>(from)]);
    int best = -1, least = 0;
    for (size_t k = 0; k < p.boxes.size(); ++k) {
        if (static_cast<int>(k) == from) continue;
        const auto [x, y] = middle(p.boxes[k]);
        const int along = dx ? (x - fx) * dx : (y - fy) * dy, aside = std::abs(dx ? y - fy : x - fx);
        if (along <= 0) continue;
        const int score = along + 2 * aside;
        if (best < 0 || score < least) best = static_cast<int>(k), least = score;
    }
    return best;
}

// ---------------------------------------------------------------- wires

namespace {

using Points = std::vector<std::pair<int, int>>;

constexpr int kDx[4] = {1, 0, -1, 0}, kDy[4] = {0, 1, 0, -1};

// The corners alone.
Points corners(const Points& all) {
    Points out;
    for (const auto& p : all) {
        if (!out.empty() && out.back() == p) continue;
        if (out.size() >= 2) {
            const auto &a = out[out.size() - 2], &b = out.back();
            if ((a.first == b.first && b.first == p.first && (b.second > a.second) == (p.second > b.second)) ||
                (a.second == b.second && b.second == p.second && (b.first > a.first) == (p.first > b.first))) {
                out.back() = p;
                continue;
            }
        }
        out.push_back(p);
    }
    return out;
}

struct Router {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<u8> shut, near;       // in a block, or on its edge; a cell out of one
    std::vector<u8> door;             // before a slave's port, where its masters' wires meet: no way through for others
    std::vector<int> along[2];        // the net that runs across a point, and down it (0: none)
    std::vector<int> cost, came;      // of a point reached in a direction
    std::vector<u32> seen, over;      // (by which wire's search)
    u32 search = 0;

    explicit Router(const SysPlan& p) {
        int x1 = 0, y1 = 0;
        for (size_t k = 0; k < p.boxes.size(); ++k) {
            const SysBox& b = p.boxes[k];
            x0 = k ? std::min(x0, b.x) : b.x, y0 = k ? std::min(y0, b.y) : b.y;
            x1 = k ? std::max(x1, b.x + b.w) : b.x + b.w, y1 = k ? std::max(y1, b.y + b.h) : b.y + b.h;
        }
        constexpr int kRoom = 8;
        x0 -= kRoom, y0 -= kRoom;
        w = x1 + kRoom - x0 + 1, h = y1 + kRoom - y0 + 1;
        if (!fits()) return;
        const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
        shut.assign(n, 0), near.assign(n, 0), door.assign(n, 0);
        for (std::vector<int>& a : along) a.assign(n, 0);
        cost.assign(n * 4, 0), came.assign(n * 4, -1), seen.assign(n * 4, 0), over.assign(n * 4, 0);
        for (const SysBox& b : p.boxes)
            for (int y = b.y - 1; y <= b.y + b.h + 1; ++y)
                for (int x = b.x - 1; x <= b.x + b.w + 1; ++x) {
                    const bool in = x >= b.x && x <= b.x + b.w && y >= b.y && y <= b.y + b.h;
                    (in ? shut : near)[at(x, y)] = 1;
                }
    }
    bool fits() const { return static_cast<size_t>(w) * static_cast<size_t>(h) * 4 <= kMostStates; }
    size_t at(int x, int y) const { return static_cast<size_t>(y - y0) * static_cast<size_t>(w) + static_cast<size_t>(x - x0); }

    // From one pin to another, out of the first and into the second ({}: no way).
    Points find(const SysPin& a, const SysPin& b, int net) {
        const int sx = a.x + (a.right ? 1 : -1), gx = b.x + (b.right ? 1 : -1);
        const int out = a.right ? 0 : 2, in = b.right ? 2 : 0;
        const size_t start = at(sx, a.y), goal = at(gx, b.y);
        if (shut[start] || shut[goal]) return {};
        ++search;
        using Next = std::pair<std::pair<int, u32>, size_t>;  // (what it comes to, the order it was met in: ties are the same everywhere)
        std::priority_queue<Next, std::vector<Next>, std::greater<>> todo;
        u32 order = 0;
        auto left = [&](int x, int y) { return std::abs(x - gx) + std::abs(y - b.y); };
        auto meet = [&](size_t s, int c, int from, int x, int y) {
            if (seen[s] == search && cost[s] <= c) return;
            seen[s] = search, cost[s] = c, came[s] = from;
            todo.push({{c + left(x, y), order++}, s});
        };
        meet(start * 4 + static_cast<size_t>(out), 0, -1, sx, a.y);
        while (!todo.empty()) {
            const size_t s = todo.top().second;
            todo.pop();
            if (over[s] == search) continue;
            over[s] = search;
            const size_t p = s / 4;
            const int d = static_cast<int>(s % 4), x = x0 + static_cast<int>(p % static_cast<size_t>(w)), y = y0 + static_cast<int>(p / static_cast<size_t>(w));
            if (p == goal) {
                Points way{{b.x, b.y}};
                for (int k = static_cast<int>(s); k >= 0; k = came[static_cast<size_t>(k)]) {
                    const size_t q = static_cast<size_t>(k) / 4;
                    way.emplace_back(x0 + static_cast<int>(q % static_cast<size_t>(w)), y0 + static_cast<int>(q / static_cast<size_t>(w)));
                }
                way.emplace_back(a.x, a.y);
                std::ranges::reverse(way);
                return way;
            }
            for (int e = 0; e < 4; ++e) {
                if (e == (d + 2) % 4) continue;
                const int nx = x + kDx[e], ny = y + kDy[e];
                if (nx < x0 || ny < y0 || nx >= x0 + w || ny >= y0 + h) continue;
                const size_t q = at(nx, ny);
                if (shut[q]) continue;
                const int run = along[e % 2][q], cross = along[1 - e % 2][q];
                int c = cost[s] + (run == net && along[e % 2][p] == net ? 1 : 2) + (e == d ? 0 : 7);
                if (near[q] && q != goal) c += 1;
                if (door[q] && q != goal) c += 40;
                if (run && run != net) c += 40;
                if (cross && cross != net) c += 4;
                if (q == goal) {
                    if (e == (in + 2) % 4) continue;
                    if (e != in) c += 7;
                }
                meet(q * 4 + static_cast<size_t>(e), c, static_cast<int>(s), nx, ny);
            }
        }
        return {};
    }
    void keep(const Points& way, int net) {
        for (size_t k = 1; k < way.size(); ++k) {
            const auto &a = way[k - 1], &b = way[k];
            std::vector<int>& m = along[a.first == b.first ? 1 : 0];
            for (const auto& p : {a, b})
                if (p.first >= x0 && p.second >= y0 && p.first < x0 + w && p.second < y0 + h) m[at(p.first, p.second)] = net;
        }
    }
};

}  // namespace

SysPlan sys_plan(const SysDesign& d, bool routed) {
    SysPlan p;
    for (size_t k = 0; k < d.blocks.size(); ++k) {
        const SysBlock& b = d.blocks[k];
        const std::vector<bool> right = sides(d, k);
        const SysBox box = size_of(b, right);
        std::vector<SysPin> pins;
        int rows[2] = {0, 0};
        for (size_t i = 0; i < b.ports.size(); ++i) pins.push_back({box.x + (right[i] ? box.w : 0), box.y + header(b) + 1 + kRow * rows[right[i] ? 1 : 0]++, right[i]});
        p.boxes.push_back(box);
        p.pins.push_back(std::move(pins));
    }
    if (!routed || d.wires.empty()) return p;
    // The nets: ports wired together. A slave with an address may have several
    // masters, and joins none of them to the others: who reaches what is seen
    // by each master's wires being apart up to the slave's own port.
    std::vector<size_t> first(d.blocks.size() + 1, 0);
    for (size_t k = 0; k < d.blocks.size(); ++k) first[k + 1] = first[k] + d.blocks[k].ports.size();
    std::vector<size_t> net(first.back());
    std::iota(net.begin(), net.end(), size_t{0});
    auto root = [&](SysEnd e) {
        size_t k = first[static_cast<size_t>(e.block)] + static_cast<size_t>(e.port);
        while (net[k] != k) k = net[k] = net[net[k]];
        return k;
    };
    for (const SysWire& w : d.wires)
        if (d.port(w.to).at.empty()) net[std::max(root(w.from), root(w.to))] = std::min(root(w.from), root(w.to));
    auto pin = [&](SysEnd e) -> const SysPin& { return p.pins[static_cast<size_t>(e.block)][static_cast<size_t>(e.port)]; };
    // The short ones first: the long ones go round.
    std::vector<size_t> order(d.wires.size());
    std::iota(order.begin(), order.end(), size_t{0});
    auto far = [&](size_t k) { return std::abs(pin(d.wires[k].from).x - pin(d.wires[k].to).x) + std::abs(pin(d.wires[k].from).y - pin(d.wires[k].to).y); };
    std::ranges::stable_sort(order, {}, far);
    p.routes.resize(d.wires.size());
    Router r(p);
    if (r.fits())
        for (const SysWire& w : d.wires)
            if (const SysPin& to = pin(w.to); !d.port(w.to).at.empty()) r.door[r.at(to.x + (to.right ? 1 : -1), to.y)] = 1;
    std::map<std::pair<size_t, std::pair<int, int>>, u8> arms;  // (each net's point: the ways it goes on)
    std::map<std::pair<int, int>, size_t> shared;               // (before a slave's port: the net that came there first)
    for (const size_t k : order) {
        const SysPin &a = pin(d.wires[k].from), &b = pin(d.wires[k].to);
        const size_t of = root(d.wires[k].from);
        Points way;
        if (r.fits() && !(d.wires[k].from == d.wires[k].to)) way = r.find(a, b, static_cast<int>(of) + 1);
        if (way.empty()) {  // (no way round: straight across)
            const int mx = (a.x + b.x) / 2;
            p.routes[k] = corners({{a.x, a.y}, {mx, a.y}, {mx, b.y}, {b.x, b.y}});
            if (p.routes[k].size() < 2) p.routes[k] = {{a.x, a.y}, {b.x, b.y}};
            continue;
        }
        r.keep(way, static_cast<int>(of) + 1);
        for (size_t i = 1; i < way.size(); ++i)
            for (const bool ahead : {true, false}) {
                const auto &u = way[ahead ? i - 1 : i], &v = way[ahead ? i : i - 1];
                for (int e = 0; e < 4; ++e)
                    if (v.first - u.first == kDx[e] && v.second - u.second == kDy[e]) arms[{of, u}] |= static_cast<u8>(1 << e);
            }
        if (const auto& meet = way[way.size() - 2]; !d.port(d.wires[k].to).at.empty())
            if (const auto [it, fresh] = shared.emplace(meet, of); !fresh && it->second != of) p.joins.push_back(meet);
        p.routes[k] = corners(way);
    }
    for (const auto& [at, ways] : arms)
        if (((ways >> 0) & 1) + ((ways >> 1) & 1) + ((ways >> 2) & 1) + ((ways >> 3) & 1) >= 3) p.joins.push_back(at.second);
    return p;
}

// ---------------------------------------------------------------- the drawing

namespace {

// Text in a room no wider than `room`: made smaller where it is wider.
void fitted(Drawing* out, std::string_view s, float x, float baseline, float size, float room, DiagramColour c, const DiagramFont& font, int align, bool bold = false) {
    const float w = font.width(s, size, bold);
    out->text(s, x, baseline, w > room && w > 0 ? size * room / w : size, c, font, align, bold);
}

// A line along the grid, its corners rounded.
RasterPath bent(const std::vector<DiagramVec>& p, float r) {
    RasterPath out;
    if (p.empty()) return out;
    out.move_to(p[0].x, p[0].y);
    for (size_t k = 1; k + 1 < p.size(); ++k) {
        const DiagramVec a = p[k - 1], b = p[k], c = p[k + 1];
        const float in = std::abs(b.x - a.x) + std::abs(b.y - a.y), on = std::abs(c.x - b.x) + std::abs(c.y - b.y);
        const float q = std::min({r, in / 2, on / 2});
        if (in <= 0 || on <= 0) continue;
        out.line_to(b.x - (b.x - a.x) / in * q, b.y - (b.y - a.y) / in * q);
        out.quad_to(b.x, b.y, b.x + (c.x - b.x) / on * q, b.y + (c.y - b.y) / on * q);
    }
    out.line_to(p.back().x, p.back().y);
    return out;
}

int floor_to(int v, int by) { return (v >= 0 ? v / by : -((-v + by - 1) / by)) * by; }

}  // namespace

bool sysblocks_layout(std::string_view source, const DiagramStyle& st, Drawing* out, std::string*, DiagramGeometry* geo) {
    *out = {};
    // Its first line (sys_source), and what is chosen, its last (diagram_lit).
    const size_t nl = std::min(source.find('\n'), source.size());
    const std::string head(source.substr(0, nl));
    std::string_view text = source.substr(std::min(nl + 1, source.size()));
    std::string chosen;
    if (const size_t at = text.rfind("%%chosen "); at != std::string_view::npos && (at == 0 || text[at - 1] == '\n') && text.find('\n', at) + 1 >= text.size()) {
        chosen = std::string(text.substr(at + 9));
        while (chosen.ends_with('\n')) chosen.pop_back();
        text = text.substr(0, at);
    }
    SysHeld held;
    int px = 0, py = 0, used = 0;
    held.on = std::sscanf(head.c_str(), "%%%%blocks %d %d %d %d", &held.x0, &held.y0, &held.x1, &held.y1) == 4 && held.x1 > held.x0 && held.y1 > held.y0 && held.x1 - held.x0 < 100'000 && held.y1 - held.y0 < 100'000;
    if (held.on && std::sscanf(head.c_str(), "%%%%blocks %*d %*d %*d %*d %d %d %n", &px, &py, &used) == 2 && used > 0)
        held.px = static_cast<float>(px) / 16, held.py = static_cast<float>(py) / 16, held.pull = head.substr(static_cast<size_t>(used));

    const SysDesign d = sys_read(text);
    const SysPlan plan = sys_plan(d, true);
    const SysPick pick = sys_pick(d, chosen);
    const DiagramFont& font = *st.font;
    const DiagramPalette& pal = st.palette;
    const float size = st.size, c = size * kCell;

    // What is shown: everything, and room around it (a canvas's in steps, so
    // that it does not move with every edit).
    int x0 = 0, y0 = 0, x1 = 34, y1 = 12;
    if (!plan.boxes.empty()) {
        x0 = plan.boxes[0].x, y0 = plan.boxes[0].y, x1 = x0, y1 = y0;
        for (const SysBox& b : plan.boxes) x0 = std::min(x0, b.x), y0 = std::min(y0, b.y), x1 = std::max(x1, b.x + b.w), y1 = std::max(y1, b.y + b.h);
        for (const Points& r : plan.routes)
            for (const auto& [x, y] : r) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
        if (st.canvas) x0 = floor_to(x0 - 4, 8), y0 = floor_to(y0 - 4, 8), x1 = -floor_to(-(x1 + 4), 8), y1 = -floor_to(-(y1 + 4), 8);
        else --x0, --y0, ++x1, ++y1;
    }
    if (held.on) x0 = held.x0, y0 = held.y0, x1 = held.x1, y1 = held.y1;
    const float band = d.title.empty() ? 0 : font.line(size * 1.15f) + size * 0.6f;
    out->w = static_cast<float>(x1 - x0) * c, out->h = static_cast<float>(y1 - y0) * c + band;
    const float ox = -static_cast<float>(x0) * c, oy = band - static_cast<float>(y0) * c;
    auto X = [&](float x) { return ox + x * c; };
    auto Y = [&](float y) { return oy + y * c; };
    if (geo) {
        geo->cell = c, geo->at_x = ox, geo->at_y = oy, geo->edges = static_cast<int>(d.wires.size());
        geo->grid[0] = x0, geo->grid[1] = y0, geo->grid[2] = x1, geo->grid[3] = y1;
    }
    if (!d.title.empty()) {
        out->w = std::max(out->w, font.width(d.title, size * 1.15f, true) + c * 2);
        out->text(d.title, out->w / 2, size * 0.2f + font.ascent(size * 1.15f), size * 1.15f, pal.of(kMdText), font, 1, true);
    }
    if (st.canvas && static_cast<i64>(x1 - x0) * (y1 - y0) < 100'000) {  // (the grid: a dot every four cells)
        RasterPath dots;
        const float r = size * 0.05f;
        for (int y = floor_to(y0, 4) + 4; y < y1; y += 4)
            for (int x = floor_to(x0, 4) + 4; x < x1; x += 4) dots.rect(X(static_cast<float>(x)) - r, Y(static_cast<float>(y)) - r, 2 * r, 2 * r);
        out->shape(std::move(dots), pal.tone(kMdMuted, 0.45f));
    }
    if (plan.boxes.empty()) {
        out->text(st.canvas ? "No blocks yet: a adds one" : "No blocks", out->w / 2, band + (out->h - band) / 2, size, pal.of(kMdMuted), font, 1);
        return true;
    }

    // A colour to each type, in the order they are met.
    const std::vector<u8> inks = diagram_series(pal, kMdError);
    std::vector<std::string> types;
    auto ink_of = [&](const SysPort& p) -> DiagramColour {
        if (p.is.name.empty() || inks.empty()) return pal.of(kMdMuted);
        const auto it = std::ranges::find(types, p.is.name);
        return pal.of(inks[static_cast<size_t>(it - types.begin()) % inks.size()]);
    };
    for (const SysBlock& b : d.blocks)
        for (const SysPort& p : b.ports)
            if (!p.is.name.empty() && std::ranges::find(types, p.is.name) == types.end()) types.push_back(p.is.name);
    const DiagramColour accent = pal.of(kMdAccent), red = pal.of(kMdError);

    // The wires, the chosen one over the others.
    std::vector<size_t> order(d.wires.size());
    std::iota(order.begin(), order.end(), size_t{0});
    if (pick.kind == SysPick::kWire) std::swap(order[static_cast<size_t>(pick.wire)], order.back());
    for (const size_t k : order) {
        const SysWire& w = d.wires[k];
        std::vector<DiagramVec> pts;
        for (const auto& [x, y] : plan.routes[k]) pts.push_back({X(static_cast<float>(x)), Y(static_cast<float>(y))});
        const SysPort &a = d.port(w.from), &b = d.port(w.to);
        const bool lit = pick.kind == SysPick::kWire && static_cast<size_t>(pick.wire) == k;
        const DiagramColour ink = lit ? accent : w.wrong.empty() ? ink_of(a) : red;
        const float width = size * ((a.is.width > 1 || b.is.width > 1 ? 0.15f : 0.09f) + (lit ? 0.08f : 0));
        std::vector<DiagramVec> line = pts;
        if ((b.dir == SysDir::kIn || a.dir == SysDir::kOut) && line.size() >= 2) {
            const DiagramVec from = line[line.size() - 2], tip = line.back();
            const float len = std::abs(tip.x - from.x) + std::abs(tip.y - from.y);
            if (len > 0) {
                const DiagramVec dir{(tip.x - from.x) / len, (tip.y - from.y) / len};
                const float back = std::min(diagram_head(*out, kHeadArrow, tip, dir, size * 0.62f, ink, width), len * 0.9f);
                line.back() = {tip.x - dir.x * back, tip.y - dir.y * back};
            }
        }
        std::vector<float> dash;
        if (!w.wrong.empty()) dash = {size * 0.45f, size * 0.3f};
        out->shape(bent(line, c * 0.6f), {}, ink, width, std::move(dash));
        if (geo) {
            DiagramGeometry::Line l;
            l.from = d.name(w.from), l.to = d.name(w.to);
            for (const DiagramVec& v : pts) l.pts.push_back({v.x, v.y});
            geo->lines.push_back(std::move(l));
        }
    }
    if (geo && pick.kind == SysPick::kWire) std::swap(geo->lines[static_cast<size_t>(pick.wire)], geo->lines.back());  // (in the text's order)
    for (const auto& [x, y] : plan.joins) {
        const float jx = static_cast<float>(x), jy = static_cast<float>(y);
        DiagramColour ink = pal.of(kMdText);
        for (size_t k = 0; k < d.wires.size(); ++k)
            for (size_t i = 1; i < plan.routes[k].size(); ++i) {
                const auto &u = plan.routes[k][i - 1], &v = plan.routes[k][i];
                if (x >= std::min(u.first, v.first) && x <= std::max(u.first, v.first) && y >= std::min(u.second, v.second) && y <= std::max(u.second, v.second)) ink = d.wires[k].wrong.empty() ? ink_of(d.port(d.wires[k].from)) : red;
            }
        RasterPath dot;
        dot.ellipse(X(jx), Y(jy), size * 0.2f, size * 0.2f);
        out->shape(std::move(dot), ink);
    }

    // The blocks.
    const DiagramColour page{pal.bg[0], pal.bg[1], pal.bg[2], 1};
    for (size_t k = 0; k < d.blocks.size(); ++k) {
        const SysBlock& b = d.blocks[k];
        const SysBox& r = plan.boxes[k];
        const bool lit = pick.at.block == static_cast<int>(k) && pick.kind == SysPick::kBlock;
        const float x = X(static_cast<float>(r.x)), y = Y(static_cast<float>(r.y)), w = static_cast<float>(r.w) * c, h = static_cast<float>(r.h) * c;
        const float top = static_cast<float>(header(b)) * c, round = size * 0.35f;
        RasterPath box;
        box.rect(x, y, w, h, round);
        out->shape(box, page);  // (over a wire that has no way round it)
        out->shape(box, lit ? pal.tone(kMdAccent, 0.16f) : pal.tone(kMdBorder, 0.14f));
        for (size_t i = 0; i < b.ports.size(); ++i) {  // (the chosen port's row, under its words)
            if (pick.kind != SysPick::kPort || pick.at.block != static_cast<int>(k) || pick.at.port != static_cast<int>(i)) continue;
            const SysPin& pin = plan.pins[k][i];
            const float room = static_cast<float>(cells(port_ems(b.ports[i])) + 2) * c;
            RasterPath row;
            row.rect(pin.right ? x + w - std::min(room, w) : x, Y(static_cast<float>(pin.y - 1)) + size * 0.06f, std::min(room, w), kRow * c - size * 0.12f, size * 0.25f);
            out->shape(std::move(row), pal.tone(kMdAccent, 0.34f), accent, size * 0.08f);
        }
        if (!b.ports.empty()) {
            RasterPath rule;
            rule.move_to(x, y + top), rule.line_to(x + w, y + top);
            out->shape(std::move(rule), {}, pal.tone(kMdBorder, 0.6f), size * 0.06f);
        }
        out->shape(std::move(box), {}, lit ? accent : pal.of(kMdBorder), size * (lit ? 0.17f : 0.08f));
        const std::string& label = b.label.empty() ? b.name : b.label;
        if (header(b) == 3) {
            fitted(out, label, x + w / 2, y + top / 2 + size * 0.35f, size, w - c, pal.of(kMdText), font, 1, true);
        } else {
            fitted(out, label, x + w / 2, y + top * 0.44f, size, w - c, pal.of(kMdText), font, 1, true);
            fitted(out, b.name, x + w / 2, y + top * 0.82f, size * kSmall, w - c, pal.of(kMdMuted), font, 1);
        }
        if (geo) geo->boxes.push_back({"node", b.name, x, y, w, h});
        for (size_t i = 0; i < b.ports.size(); ++i) {
            const SysPort& p = b.ports[i];
            const SysPin& pin = plan.pins[k][i];
            const SysEnd me{static_cast<int>(k), static_cast<int>(i)};
            const float at = X(static_cast<float>(pin.x)), mid = Y(static_cast<float>(pin.y)), base = mid + size * 0.35f;
            const std::string about = beside(p);
            const float name_room = static_cast<float>(cells(port_ems(p))) * c - (about.empty() ? 0 : size * (0.5f + kSmall * ems(about)));
            const float name_w = std::min(font.width(p.name, size), name_room), in = c * 0.85f;
            const float type_room = size * kSmall * ems(about) + c * 0.2f;
            bool wired = false, wrong = p.clash;
            for (const SysWire& o : d.wires)
                if (o.from == me || o.to == me) wired = true, wrong = wrong || !o.wrong.empty();
            fitted(out, p.name, pin.right ? at - in : at + in, base, size, name_room, pal.of(kMdText), font, pin.right ? 2 : 0);
            if (!about.empty()) fitted(out, about, pin.right ? at - in - name_w - size * 0.5f : at + in + name_w + size * 0.5f, base, size * kSmall, type_room, wrong ? red : pal.of(kMdMuted), font, pin.right ? 2 : 0);
            RasterPath dot;
            const float q = size * 0.24f;
            if (p.dir == SysDir::kIo) {
                const RasterPoint diamond[4] = {{at - q * 1.25f, mid}, {at, mid - q * 1.25f}, {at + q * 1.25f, mid}, {at, mid + q * 1.25f}};
                dot.polygon(diamond, 4);
            } else {
                dot.ellipse(at, mid, q, q);
            }
            const DiagramColour ink = ink_of(p);
            if (!wired || p.dir != SysDir::kIn) out->shape(std::move(dot), wired ? ink : page, ink, size * 0.1f);  // (a wired input has its wire's arrow)
            const float bx = pin.right ? x + w / 2 : x;
            if (geo) geo->boxes.push_back({"port", d.name(me), bx, mid - c, w / 2, 2 * c});
        }
    }

    // Wires' labels, and what is wrong with them, over the lines: on the
    // longest stretch across (else down).
    for (size_t k = 0; k < d.wires.size(); ++k) {
        const SysWire& w = d.wires[k];
        const Points& r = plan.routes[k];
        size_t best = 1;
        int longest = -1;
        for (size_t i = 1; i < r.size(); ++i) {
            const int across = std::abs(r[i].first - r[i - 1].first), down = std::abs(r[i].second - r[i - 1].second);
            const int len = across * 2 + down;
            if (len > longest) longest = len, best = i;
        }
        const float mx = X(static_cast<float>(r[best].first + r[best - 1].first) / 2), my = Y(static_cast<float>(r[best].second + r[best - 1].second) / 2);
        const float small = size * kSmall, tag_h = small * 1.5f;
        const bool lit = pick.kind == SysPick::kWire && static_cast<size_t>(pick.wire) == k;
        if (geo) geo->boxes.push_back({"wire", sys_wire_id(k), mx - c, my - c, 2 * c, 2 * c});
        if (!w.mark.empty()) {
            const float tw = font.width(w.mark, small, true) + small * 0.9f;
            RasterPath tag;
            tag.rect(mx - tw / 2, my - tag_h / 2, tw, tag_h, tag_h * 0.3f);
            out->shape(tag, page);
            out->shape(std::move(tag), pal.tone(kMdError, 0.2f), lit ? accent : red, size * (lit ? 0.16f : 0.08f));
            out->text(w.mark, mx, my + small * 0.35f, small, red, font, 1, true);
        }
        if (!w.label.empty()) {
            const float tw = font.width(w.label, small) + small * 0.4f, base = my - (w.mark.empty() ? small * 0.45f : tag_h / 2 + small * 0.4f);
            RasterPath under;
            under.rect(mx - tw / 2, base - small * 0.85f, tw, small * 1.1f, small * 0.2f);
            out->shape(std::move(under), {page.r, page.g, page.b, 0.85f});
            out->text(w.label, mx, base, small, lit ? accent : pal.of(kMdText), font, 1);
        }
    }

    // A wire being pulled from a port.
    if (const SysEnd e = held.pull.empty() ? SysEnd{} : d.end(held.pull); e.port >= 0) {
        const SysPin& pin = plan.pins[static_cast<size_t>(e.block)][static_cast<size_t>(e.port)];
        RasterPath line;
        line.move_to(X(static_cast<float>(pin.x)), Y(static_cast<float>(pin.y)));
        line.line_to(X(held.px), Y(held.py));
        out->shape(std::move(line), {}, accent, size * 0.13f, {size * 0.4f, size * 0.25f});
        RasterPath dot;
        dot.ellipse(X(held.px), Y(held.py), size * 0.25f, size * 0.25f);
        out->shape(std::move(dot), accent);
    }
    return true;
}

}  // namespace blit
