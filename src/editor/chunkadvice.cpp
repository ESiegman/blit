// What an array's chunks cost its readers (chunkadvice.hpp).
#include "chunkadvice.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace blit {

namespace {

constexpr u64 kSuits = 1 << 20;        // a chunk of about this many bytes suits most readers
constexpr u64 kLeast = 128 << 10;      // and one under this costs more to find than to read
constexpr double kFine = 4;            // times what is wanted: not worth changing

std::string bytes_text(u64 n) {
    char b[48];
    if (n < 1024) std::snprintf(b, sizeof b, "%llu bytes", static_cast<unsigned long long>(n));
    else {
        static const char* const kUnits[] = {"KB", "MB", "GB", "TB", "PB", "EB"};
        double v = static_cast<double>(n) / 1024;
        size_t u = 0;
        while (v >= 1023.95 && u + 1 < std::size(kUnits)) v /= 1024, ++u;
        std::snprintf(b, sizeof b, v < 9.95 ? "%.1f %s" : "%.0f %s", v, kUnits[u]);
    }
    return b;
}

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string times_text(double t) {
    char b[32];
    if (t < 9.95) std::snprintf(b, sizeof b, "%.1f", t);
    else return commas(static_cast<u64>(std::llround(std::min(t, 1e18))));
    return b;
}

std::string shape_of(const std::vector<u64>& s) {
    std::string out;
    for (const u64 v : s) out += (out.empty() ? "" : " \xC3\x97 ") + std::to_string(v);
    return out;
}

u64 pieces_along(u64 length, u64 chunk) { return chunk ? (length + chunk - 1) / chunk : 0; }

u64 times(u64 a, u64 b) {
    u64 r = 0;
    return __builtin_mul_overflow(a, b, &r) ? ~0ull : r;
}

std::string md(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '\n' || c == '\r') out += ' ';
        else {
            if (c == '|' || c == '\\' || c == '`' || c == '*' || c == '_' || c == '<' || c == '[' || c == '$') out += '\\';
            out += c;
        }
    }
    return out;
}

// The axes scaled alike until their product is `cells`, none below 1 or past its length.
void grow_alike(const std::vector<u64>& shape, const std::vector<size_t>& axes, double cells, std::vector<u64>* chunk) {
    std::vector<size_t> open = axes;
    for (;;) {
        double all = 1;
        for (const size_t k : open) all *= static_cast<double>(shape[k]);
        if (open.empty()) return;
        const double by = std::pow(cells / all, 1.0 / static_cast<double>(open.size()));
        // (One too short to be cut that far stays at 1, and the others share what it left.)
        const auto low = std::ranges::find_if(open, [&](size_t k) { return static_cast<double>(shape[k]) * by < 1; });
        if (low == open.end()) {
            for (const size_t k : open) (*chunk)[k] = std::clamp<u64>(static_cast<u64>(std::llround(static_cast<double>(shape[k]) * std::min(by, 1.0))), 1, std::max<u64>(1, shape[k]));
            return;
        }
        (*chunk)[*low] = 1;
        open.erase(low);
    }
}

// A Markdown table whose columns line up as text too (its page is read as it
// stands): the first and the last to the left, those of numbers to the right.
std::string table(const std::vector<std::vector<std::string>>& rows) {
    auto wide = [](const std::string& t) { return static_cast<size_t>(std::ranges::count_if(t, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); };
    const size_t cols = rows.front().size();
    std::vector<size_t> w(cols, 3);
    for (const auto& r : rows)
        for (size_t c = 0; c < cols; ++c) w[c] = std::max(w[c], wide(r[c]));
    std::string out;
    for (size_t i = 0; i < rows.size(); ++i) {
        for (size_t c = 0; c < cols; ++c) {
            const std::string gap(w[c] - wide(rows[i][c]), ' ');
            out += "| " + (c && c + 1 < cols ? gap + rows[i][c] : rows[i][c] + gap) + " ";
        }
        out += "|\n";
        if (i) continue;
        for (size_t c = 0; c < cols; ++c) out += c && c + 1 < cols ? "|" + std::string(w[c] + 1, '-') + ":" : "|" + std::string(w[c] + 2, '-');
        out += "|\n";
    }
    return out;
}

}  // namespace

u64 cell_bytes(const ArrayNode& n) {
    if (n.type.size) return n.type.size;
    u64 sum = 0;
    for (const ArrayField& f : n.type.fields) sum += f.type.size ? f.type.size : 16;
    return sum ? sum : 16;
}

AccessCost access_cost(const ArrayNode& n, const std::vector<u64>& chunk, const std::vector<bool>& along) {
    AccessCost c;
    c.along = along;
    const size_t nd = n.shape.size();
    c.wanted = cell_bytes(n);
    for (size_t k = 0; k < nd; ++k)
        if (along[k]) c.wanted = times(c.wanted, n.shape[k]);
    if (chunk.size() == nd && nd) {
        c.pieces = 1;
        for (size_t k = 0; k < nd; ++k)
            if (along[k]) c.pieces = times(c.pieces, pieces_along(n.shape[k], chunk[k]));
        c.unpacked = times(c.pieces, array_product(chunk, cell_bytes(n)));
        return c;
    }
    // In one piece: a run is as many of the last axes as are read whole, and
    // the first one read before them; each record a run of its own.
    c.unpacked = c.wanted;
    c.pieces = 1;
    size_t k = nd;
    while (k && along[k - 1]) --k;
    for (size_t j = 0; j < k; ++j)
        if (along[j]) c.pieces = times(c.pieces, n.shape[j]);
    if (n.storage.records && k == 0 && nd) c.pieces = times(c.pieces, n.shape[0]);
    return c;
}

std::vector<u64> chunks_for(const ArrayNode& n, const std::vector<bool>& along) {
    std::vector<u64> chunk(n.shape.size(), 1);
    std::vector<size_t> in, out;
    double wanted = 1;
    for (size_t k = 0; k < n.shape.size(); ++k) {
        if (!along[k]) out.push_back(k);
        else in.push_back(k), wanted *= static_cast<double>(std::max<u64>(1, n.shape[k]));
    }
    const double size = static_cast<double>(cell_bytes(n)), suits = std::max(1.0, static_cast<double>(kSuits) / size), least = std::max(1.0, static_cast<double>(kLeast) / size);
    if (std::ranges::find(n.shape, 0ull) != n.shape.end()) return chunk;
    if (wanted >= suits) grow_alike(n.shape, in, suits, &chunk);
    else {
        for (const size_t k : in) chunk[k] = n.shape[k];
        if (wanted < least) grow_alike(n.shape, out, least / wanted, &chunk);
    }
    return chunk;
}

std::vector<AccessCost> access_costs(const ArrayNode& n) {
    const size_t nd = n.shape.size();
    std::vector<AccessCost> out;
    auto add = [&](std::vector<bool> along, std::string what) {
        if (std::ranges::find(out, along, &AccessCost::along) != out.end()) return;
        AccessCost c = access_cost(n, n.storage.chunk, along);
        c.what = std::move(what);
        c.better = chunks_for(n, along);
        c.better_times = access_cost(n, c.better, along).times();
        out.push_back(std::move(c));
    };
    if (nd >= 2) {
        for (size_t k = 0; k < nd; ++k) {
            std::vector<bool> a(nd, false);
            a[k] = true;
            add(std::move(a), "along " + n.axis(k));
        }
        if (nd > 3) {
            std::vector<bool> a(nd, false);
            a[nd - 1] = a[nd - 2] = true;
            add(std::move(a), "a page of " + n.axis(nd - 2) + ", " + n.axis(nd - 1));
        }
        for (size_t k = 0; k < nd && nd > 2; ++k) {
            std::vector<bool> a(nd, true);
            a[k] = false;
            std::string others;
            for (size_t j = 0; j < nd; ++j)
                if (j != k) others += (others.empty() ? "" : ", ") + n.axis(j);
            add(std::move(a), "one " + n.axis(k) + ", all " + others);
        }
    } else if (nd == 1) {
        add({false}, "one cell");
    }
    if (nd) add(std::vector<bool>(nd, true), "all of it");
    return out;
}

std::vector<std::string> chunk_advice(const ArrayNode& n, const ArrayStorage& m) {
    std::vector<std::string> out;
    const size_t nd = n.shape.size();
    if (!nd || !n.cells()) return out;
    const std::vector<AccessCost> costs = access_costs(n);
    const u64 all = array_product(n.shape, cell_bytes(n));
    if (m.chunk.empty()) {
        const AccessCost* worst = nullptr;
        for (const AccessCost& c : costs)
            if (c.pieces > 1000 && (!worst || c.pieces > worst->pieces)) worst = &c;
        if (m.records) out.push_back("It is kept a record at a time, between the other variables' records: reading it along **" + md(n.axis(0)) + "** skips over theirs.");
        if (worst) out.push_back("It is in one piece, so nothing is read that is not wanted, but reading it **" + md(worst->what) + "** takes " + commas(worst->pieces) + " separate reads. Chunks would keep what is read together in one place.");
        else if (out.empty()) out.push_back("It is in one piece: small enough, or read in its own order, that chunks would bring nothing.");
        return out;
    }
    const u64 one = array_product(m.chunk, cell_bytes(n));
    u64 count = 1;
    for (size_t k = 0; k < nd; ++k) count = times(count, pieces_along(n.shape[k], m.chunk[k]));
    // The ways it is good and bad for.
    const AccessCost *best = nullptr, *worst = nullptr;
    for (const AccessCost& c : costs) {
        if (&c == &costs.back() || c.what == "one cell") continue;  // (all of it: any chunks do)
        if (!best || c.times() < best->times()) best = &c;
        if (!worst || c.times() > worst->times()) worst = &c;
    }
    if (best && worst->times() > kFine && worst->times() > 2 * worst->better_times)
        out.push_back("Its chunks suit reading **" + md(best->what) + "** (" + times_text(best->times()) + " times what is wanted is unpacked), and cost most **" + md(worst->what) + "**: " + commas(worst->pieces) +
                      " chunks, " + times_text(worst->times()) + " times what is wanted. If that is how you read it, chunks of " + shape_of(worst->better) + " bring it to " + times_text(worst->better_times) +
                      "; if you read it both ways, " + shape_of(chunks_for(n, std::vector<bool>(nd, true))) + " cost none of them much.");
    else if (best) out.push_back("Its chunks suit every way of reading it: none unpacks much more than is wanted, or no chunks would do much better.");
    // What is kept between reads.
    if (m.cache && one > m.cache)
        out.push_back("A chunk is " + bytes_text(one) + " unpacked, more than the " + bytes_text(m.cache) + " the library keeps: reading a few cells at a time unpacks the same chunk again each time. Read a whole chunk at a time, or open the file with a larger cache (h5py: `rdcc_nbytes=" +
                      std::to_string(one * 2) + "`).");
    else if (m.cache && nd >= 2) {
        // A page after another, along the axis before: the chunks of one page are used again by the next.
        std::vector<bool> page(nd, false);
        page[nd - 1] = true;
        if (nd > 2) page[nd - 2] = true;
        const size_t next = nd > 2 ? nd - 3 : 0;
        const AccessCost c = access_cost(n, m.chunk, page);
        if (m.chunk[next] > 1 && n.shape[next] > 1 && c.unpacked > m.cache)
            out.push_back("Going along **" + md(n.axis(next)) + "** one at a time uses the same " + commas(c.pieces) + " chunks " + std::to_string(std::min(m.chunk[next], n.shape[next])) + " times over, and " + bytes_text(c.unpacked) + " of them do not fit the " + bytes_text(m.cache) +
                          " the library keeps, so each is unpacked every time. Read " + std::to_string(std::min(m.chunk[next], n.shape[next])) + " at once, or open the file with a larger cache (h5py: `rdcc_nbytes=" + std::to_string(c.unpacked) + "`).");
    }
    if (one < (16 << 10) && count > 1000)
        out.push_back("There are " + commas(count) + " chunks of only " + bytes_text(one) + ": finding each costs more than reading it. " + (m.file_each && m.shard.empty() ? "Larger ones, or many to a shard, " : "Larger ones ") + "(about 1 MB) are read faster.");
    else if (m.file_each && m.shard.empty() && count > 100'000) out.push_back("Each chunk is a file: " + commas(count) + " of them. Larger chunks, or shards (Zarr 3), keep many in one.");
    if (one > (256ull << 20)) out.push_back("A chunk is " + bytes_text(one) + " unpacked, and that much memory is used to read one cell of it.");
    // How it is packed.
    const ArrayFilter* packs = nullptr;
    bool shuffles = false;
    for (const ArrayFilter& f : m.filters) {
        if (f.does == ArrayFilter::kPacks) packs = &f;
        shuffles |= f.does != ArrayFilter::kPacks && f.does != ArrayFilter::kChecks;
        shuffles |= f.name.find("shuffle") != std::string::npos;
    }
    const u64 written = m.there == ArrayStorage::kNotKnown ? all : std::min(all, times(m.there, one));
    if (m.stored != ArrayStorage::kNotKnown && m.stored && written) {
        const double ratio = static_cast<double>(written) / static_cast<double>(m.stored);
        if (packs && ratio < 1.1) out.push_back("Packing it with " + md(packs->text()) + " saves next to nothing (" + times_text(ratio) + " to 1), and every read pays for the unpacking: it is better left unpacked, or " + (shuffles ? "rounded first if its last digits mean nothing." : "shuffled first."));
        else if (packs && !shuffles && n.type.number() && n.type.size > 1) out.push_back("It is packed with " + md(packs->text()) + " and not shuffled first: a shuffle costs almost nothing and usually makes numbers of " + std::to_string(n.type.size) + " bytes pack smaller.");
    }
    if (packs && packs->name == "gzip" && packs->level > 6) out.push_back("gzip " + std::to_string(packs->level) + " takes far longer to write than gzip 4 for little less space; reading is the same.");
    if (!packs && n.type.number() && all > (16ull << 20)) out.push_back("It is not packed. Shuffled and packed (gzip 4, or zstd where every reader has it), numbers like these often take half the space.");
    return out;
}

std::string array_page(const ArrayNode& n, const std::string& format, const ArrayStorage& m, const std::string& rechunk, const std::string& language) {
    std::string s = "# " + md(n.path) + "\n\n";
    auto attributes = [&] {
        if (n.attrs.empty()) return;
        s += "## Attributes\n\n";
        for (const auto& [k, v] : n.attrs) s += "- " + md(k) + ": " + md(v) + "\n";
        s += "\n";
    };
    if (n.kind != ArrayNode::kArray) {
        s += n.kind == ArrayNode::kGroup ? "A group (" + format + ").\n\n" : "A dimension of " + std::to_string(n.shape.empty() ? 0 : n.shape[0]) + ", with no values of its own (" + format + ").\n\n";
        attributes();
        return s;
    }
    const u64 one = array_product(m.chunk, cell_bytes(n)), all = array_product(n.shape, cell_bytes(n));
    auto fact = [&](const std::string& k, const std::string& v) {
        if (!v.empty()) s += "- " + k + ": " + v + "\n";
    };
    fact("Shape", md(n.shape_text()) + (n.dims_text().empty() ? "" : ", " + md(n.dims_text())));
    fact("Type", md(n.type.name));
    fact("Format", format);
    fact("Unpacked", bytes_text(all) + (n.type.size || n.type.kind == 'V' ? "" : " (text: a guess)"));
    if (m.stored != ArrayStorage::kNotKnown) {
        const u64 written = m.there == ArrayStorage::kNotKnown ? all : std::min(all, times(m.there, one));
        fact("In the file", bytes_text(m.stored) + (m.stored && written ? " (" + times_text(static_cast<double>(written) / static_cast<double>(m.stored)) + " to 1)" : std::string()));
    } else fact("In the file", "not known (too many files to ask the size of each)");
    if (m.chunk.empty()) fact("Kept", m.records ? "a record at a time, between other variables' records" : "in one piece, not packed");
    else {
        u64 count = 1;
        for (size_t k = 0; k < n.shape.size(); ++k) count = times(count, pieces_along(n.shape[k], m.chunk[k]));
        fact("Chunks", shape_of(m.chunk) + ", " + bytes_text(one) + " each unpacked; " + commas(count) + " in all");
        if (!m.shard.empty()) fact("Shards", shape_of(m.shard) + " (a file each)");
        if (m.there != ArrayStorage::kNotKnown) fact(m.shard.empty() ? "Written" : "Shards written", commas(m.there) + (m.shard.empty() && m.there < count ? ", the others all the fill value" : ""));
        if (m.least != ArrayStorage::kNotKnown) fact("Smallest and largest", bytes_text(m.least) + ", " + bytes_text(m.most));
        fact("Packing", md(m.filters_text()));
        if (m.cache) fact("Kept unpacked", bytes_text(m.cache) + " by the library, unless a program asks for more");
    }
    fact("Fill value", md(n.fill));
    s += "\n";
    if (!n.shape.empty() && n.cells()) {
        const bool chunks = !m.chunk.empty();
        s += "## What reading it costs\n\n";
        std::vector<std::vector<std::string>> cells = {chunks ? std::vector<std::string>{"Reading", "Chunks", "Times", "Suited by"} : std::vector<std::string>{"Reading", "Wanted", "Reads", "Suited by"}};
        for (const AccessCost& c : access_costs(n)) {
            const bool fine = chunks ? c.times() <= kFine || c.times() <= 2 * c.better_times : c.pieces <= 1000;
            const std::string better = fine ? std::string("as it is") : shape_of(c.better);
            // (Few and narrow columns: the page is read in half a window.)
            if (chunks) cells.push_back({md(c.what), commas(c.pieces), times_text(c.times()), better});
            else cells.push_back({md(c.what), bytes_text(c.wanted), commas(c.pieces), better});
        }
        s += table(cells) + "\n";
        s += chunks ? "Chunks: how many are read. Times: how much is unpacked for each byte wanted. Suited by: chunks that would cost that way of reading least.\n\n"
                    : "Reads: the separate places in the file it is read from. Suited by: chunks that would cost that way of reading least.\n\n";
        const std::vector<std::string> advice = chunk_advice(n, m);
        if (!advice.empty()) {
            s += "## Advice\n\n";
            for (const std::string& a : advice) s += "- " + a + "\n";
            s += "\n";
        }
        if (!rechunk.empty()) s += "To write it again in other chunks (these cost no way of reading much; put another row's in their place for one way):\n\n```" + language + "\n" + rechunk + "\n```\n\n";
    }
    attributes();
    return s;
}

}  // namespace blit
