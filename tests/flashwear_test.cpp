// Flash wear (flashwear.hpp) read from images that LittleFS and ESP-IDF's
// wear levelling wrote themselves on a simulated flash that counted its
// erases (tests/flashwear/, each with those counts in it).
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "flashwear.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

// (A line: an address, 16 bytes, and "x3" when three such rows follow each other.)
static std::string load(const std::string& path, std::vector<u64>* real) {
    std::ifstream f(path);
    std::string out, line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string a, b, times;
        if (const size_t at = line.find("real erases: "); at != std::string::npos) {
            in.seekg(static_cast<std::streamoff>(at + 13));
            for (u64 n; in >> n;) real->push_back(n);
        }
        if (line.empty() || line[0] == '#') continue;
        in >> a >> b >> times;
        if (a == "size") {
            out.assign(std::stoul(b), '\xff');
            continue;
        }
        const size_t at = std::stoul(a, nullptr, 16), n = times.empty() ? 1 : std::stoul(times.substr(1));
        std::string row;
        for (size_t i = 0; i < b.size(); i += 2) row += static_cast<char>(std::stoul(b.substr(i, 2), nullptr, 16));
        for (size_t i = 0; i < n; ++i) out.replace(at + i * 16, 16, row);
    }
    return out;
}

static std::string uses(const FlashWear& w) {
    std::string s;
    for (const WearSector& x : w.sectors) s += "fdmsk"[static_cast<size_t>(x.use)];
    return s;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/flashwear";
    std::string why;
    FlashWear w;
    std::vector<u64> real;
    const std::string lfs = load(dir + "/littlefs.hex", &real);
    check("LittleFS", flash_wear_read(lfs, &w, &why) ? w.layer + " " + std::to_string(w.sector) + " " + std::to_string(w.sectors.size()) : why, "LittleFS 2.1 512 32");
    check("what each sector is for", uses(w), "mmffffffffmmmmdddfffffffffffffdd");
    size_t counted = 0, wrong = 0;
    for (size_t i = 0; i < w.sectors.size() && i < real.size(); ++i)
        if (w.sectors[i].known != WearKnown::kNothing) ++counted, wrong += w.sectors[i].erases != real[i];
    check("its metadata's counts are the real ones", std::to_string(counted) + " " + std::to_string(wrong), "6 0");
    check("the superblock's are exact", wear_known_name(w.sectors[0].known), "counted");
    check("another directory's may be older than the sector", wear_known_name(w.sectors[12].known), "its directory's count");
    check("the most worn known", std::to_string(wear_summary(w).worst) + " " + std::to_string(wear_summary(w).most), "12 21");
    check("a sector in words", wear_sector_words(w, 12, 0x110000, 100000),
          "Sector 12 \xC2\xB7 0x111800 \xC2\xB7 metadata \xC2\xB7 erased about 21 times (its directory's count) \xC2\xB7 0.02% of 100000 \xC2\xB7 paired with sector 13");
    check("one with no count", wear_sector_words(w, 14, 0, 100000), "Sector 14 \xC2\xB7 0x01c00 \xC2\xB7 file data \xC2\xB7 erases not counted");
    has("the page", wear_markdown(w, "storage", 0, 1000), "the most worn is sector 12, erased 21 times: 2.1% of the 1000");
    has("says what has no count", wear_markdown(w, "storage", 0, 1000), "Sectors of file data and free ones have no count");
    check("cut short", flash_wear_read(std::string_view(lfs).substr(0, 9000), &w, &why) ? std::to_string(w.sectors.size()) : why, "17");
    has("says so", w.notes.at(0), "17 of the filesystem's 32 blocks");
    std::string hurt = lfs;
    hurt.replace(0, 512, std::string(512, '\0'));
    check("half of the superblock's pair lost", flash_wear_read(hurt, &w, &why) ? uses(w).substr(0, 14) : why, "mmffffffffmmmm");
    hurt.replace(600, 200, std::string(200, '\0'));
    check("both halves", flash_wear_read(hurt, &w, &why) ? "read" : why, "its LittleFS superblock is damaged");

    real.clear();
    const std::string wl = load(dir + "/wearlevelling.hex", &real);
    check("ESP-IDF", flash_wear_read(wl, &w, &why) ? w.layer + " " + std::to_string(w.sector) + " " + std::to_string(w.sectors.size()) : why, "ESP-IDF wear levelling 4096 12");
    check("the spare and the layer's own", uses(w), "dsdddddddkkk");
    u64 sum = 0, theirs = 0;
    for (size_t i = 0; i < 9; ++i) sum += w.sectors[i].erases, theirs += real[i];
    check("the average is the real one, nearly", std::abs(static_cast<double>(sum) / static_cast<double>(theirs) - 1) < 0.03 ? "yes" : std::to_string(sum) + " of " + std::to_string(theirs), "yes");
    check("its state's sectors, exactly", std::to_string(w.sectors[9].erases) + " " + std::to_string(w.sectors[10].erases) + " " + std::to_string(w.sectors[11].erases), "8 8 1");
    // (What the layer wrote in each sector says which one of the filesystem's it is.)
    size_t right = 0;
    for (size_t i = 0; i < 9; ++i)
        if (i != 1 && w.sectors[i].about == "the filesystem's sector " + wl.substr(i * 4096 + 8, 1)) ++right;
    check("which of the filesystem's sectors each one holds", std::to_string(right), "8");
    std::string plain, order;
    check("undone", wear_esp_plain(wl, &plain, &why) ? std::to_string(plain.size()) : why, "32768");
    for (size_t i = 0; i < plain.size(); i += 4096) order += plain[i + 8];
    check("the filesystem's sectors in their order", order, "01234567");
    check("none there", wear_esp_plain(lfs, &plain, &why) ? "undone" : why, "no ESP-IDF wear levelling is in it");
    has("its count starts over", wear_markdown(w, "ffat", 0, 100000), "after about 128 erases of each sector");
    check("found in a longer file", flash_wear_read(wl + std::string(8192, '\xff'), &w, &why) ? std::to_string(w.sectors.size()) : why, "12");
    hurt = wl;
    hurt[9 * 4096 + 8] = 1;
    check("the state's first copy damaged", flash_wear_read(hurt, &w, &why) ? w.notes.back().substr(0, 40) : why, "The first copy of its state is damaged (");
    hurt[10 * 4096 + 8] = 1;
    check("both", flash_wear_read(hurt, &w, &why) ? "read" : why, "both copies of its wear levelling's state are damaged");

    check("erased flash", flash_wear_read(std::string(65536, '\xff'), &w, &why) ? "read" : why.substr(0, 18), "it is erased flash");
    has("something else", flash_wear_read(std::string(65536, 'a'), &w, &why) ? "read" : why, "no LittleFS or ESP-IDF wear levelling in it (SPIFFS keeps no count");
    check("nothing", flash_wear_read("", &w, &why) ? "read" : why, "it is empty");
    // Any byte wrong, any length: read or refused, never past the end.
    for (const std::string* const img : {&lfs, &wl})
        for (size_t i = 0; i < 4000; ++i) {
            std::string b = *img;
            b[i * 7919 % b.size()] ^= static_cast<char>(1 << i % 8);
            flash_wear_read(i % 5 ? b : b.substr(0, i * 11 % b.size()), &w, &why);
        }
    if (!failed) std::printf("flashwear: all passed\n");
    return failed ? 1 : 0;
}
