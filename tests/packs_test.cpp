// CMSIS-Pack (packs.hpp): the index's entries, a description's books and
// SVD, and what is taken out of a pack (a zip): each named so that it is
// written under the pack's own folder, and nothing named otherwise read.
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "packs.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void put(std::string* to, unsigned v, int bytes) {
    for (int i = 0; i < bytes; ++i) to->push_back(static_cast<char>(i < 4 ? v >> (8 * i) & 0xff : 0));
}

// A zip of files as they are (stored, not deflated).
static std::string zip_of(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out, dir;
    for (const auto& [name, text] : files) {
        const auto at = static_cast<unsigned>(out.size()), size = static_cast<unsigned>(text.size()), n = static_cast<unsigned>(name.size());
        put(&out, 0x04034b50, 4), put(&out, 20, 2), put(&out, 0, 8), put(&out, 0, 4), put(&out, size, 4), put(&out, size, 4), put(&out, n, 2), put(&out, 0, 2);
        out += name + text;
        put(&dir, 0x02014b50, 4), put(&dir, 20, 2), put(&dir, 20, 2), put(&dir, 0, 8), put(&dir, 0, 4), put(&dir, size, 4), put(&dir, size, 4), put(&dir, n, 2);
        put(&dir, 0, 2), put(&dir, 0, 2), put(&dir, 0, 2), put(&dir, 0, 2), put(&dir, 0, 4), put(&dir, at, 4);
        dir += name;
    }
    const auto count = static_cast<unsigned>(files.size()), start = static_cast<unsigned>(out.size()), size = static_cast<unsigned>(dir.size());
    out += dir;
    put(&out, 0x06054b50, 4), put(&out, 0, 4), put(&out, count, 2), put(&out, count, 2), put(&out, size, 4), put(&out, start, 4), put(&out, 0, 2);
    return out;
}

int main() {
    std::string why, said;
    for (const char* name : {"SVD/a.svd", "a.svd", "Docs/a..b.pdf", "...", "", "/a.svd", "../a.svd", "Docs/../../a.svd", "Docs/..", "Docs//a.pdf", "./a.svd", "Docs/", "Docs\\a.pdf"})
        said += std::string(name) + (pack_path_ok(name) ? " yes; " : " no; ");
    check("a file's name in a pack", said,
          "SVD/a.svd yes; a.svd yes; Docs/a..b.pdf yes; ... yes;  no; /a.svd no; ../a.svd no; Docs/../../a.svd no; Docs/.. no; Docs//a.pdf no; ./a.svd no; Docs/ no; Docs\\a.pdf no; ");

    std::vector<PackRef> refs;
    said.clear();
    const bool index = pack_index_read(R"(<index><pindex>
        <pdsc vendor="Acme" name="One_DFP" version="1.0.0" url="https://a.invalid/packs"/>
        <pdsc vendor="Acme/.." name="Two_DFP" version="1.0.0" url="https://a.invalid/packs"/>
        <pdsc vendor="Acme" name="x/../../Three" version="1.0.0" url="https://a.invalid/packs"/>
        <pdsc vendor="Acme" name="Four" version="1/../../4" url="https://a.invalid/packs"/>
        <pdsc vendor="Acme" name="Five" url="https://a.invalid/packs/"/>
        </pindex></index>)", &refs, &why);
    for (const PackRef& r : refs) said += r.pdsc() + " " + r.pack() + "; ";
    check("the index: its packs, those whose names are parts of a file's name", (index ? "" : why) + said,
          "https://a.invalid/packs/Acme.One_DFP.pdsc https://a.invalid/packs/Acme.One_DFP.1.0.0.pack; https://a.invalid/packs/Acme.Five.pdsc https://a.invalid/packs/Acme.Five..pack; ");

    std::vector<PackDevice> devices;
    said.clear();
    const bool read = pack_pdsc_read(R"(<package><devices><family Dfamily="F">
        <book name="Docs\rm.pdf" title="Manual"/> <book name="../../notes.pdf" title="Out of it"/> <book name="/etc/notes.pdf" title="Not in it"/>
        <book name="https://a.invalid/../ds.pdf" title="Datasheet"/>
        <debug svd="SVD\f.svd"/>
        <device Dname="F1"/> <device Dname="F2"><debug svd="SVD/../../f2.svd"/></device> <device Dname="F3"><debug svd="SVD/f3.svd"/></device>
        </family></devices></package>)", &devices, &why);
    for (const PackDevice& d : devices) {
        said += d.name + ":";
        for (const PackBook& b : d.books) said += " " + b.name;
        said += " " + d.svd + "; ";
    }
    check("a description: the books and SVD files under the pack's folder, and web addresses", (read ? "" : why) + said,
          "F1: Docs/rm.pdf https://a.invalid/../ds.pdf SVD/f.svd; F2: Docs/rm.pdf https://a.invalid/../ds.pdf SVD/f.svd; F3: Docs/rm.pdf https://a.invalid/../ds.pdf SVD/f3.svd; ");

    // Only a small "x" stands for any character: a chip's name may have an X of its own.
    const std::vector<PackDevice> chips = {{"STM32F407VGTx", {}, ""}, {"MIMXRT1062", {}, ""}};
    const auto found = [&](const char* chip) {
        const PackDevice* d = pack_device(chips, chip);
        return d ? d->name : std::string("none");
    };
    check("a chip's device", found("stm32f407vgt6") + " " + found("MIMXRT1062DVL6A") + " " + found("MIMQRT1062DVL6A"), "STM32F407VGTx MIMXRT1062 none");

    std::map<std::string, std::string> got;
    said.clear();
    const bool taken = pack_extract(zip_of({{"Docs/rm.pdf", "manual"}, {"../out.pdf", "out"}, {"/abs.pdf", "abs"}, {"SVD\\f.svd", "svd"}, {"other", "other"}}), {"Docs/rm.pdf", "../out.pdf", "/abs.pdf", "SVD/f.svd"}, &got, &why);
    for (const auto& [name, text] : got) said += name + "=" + text + "; ";
    check("a pack: the files asked for, none named out of its folder", (taken ? "" : why) + said, "Docs/rm.pdf=manual; SVD/f.svd=svd; ");
    // One that says it unpacks to 4 GB: no room is made for that.
    std::string lie = zip_of({{"a.svd", "abc"}});
    const size_t dir = lie.find("PK\1\2");
    lie[8] = lie[dir + 10] = 8;  // (deflated)
    for (size_t i = 0; i < 4; ++i) lie[22 + i] = lie[dir + 24 + i] = static_cast<char>(i ? 0xff : 0xfe);
    got.clear(), why.clear();
    check("a pack whose sizes are a lie", pack_extract(lie, {"a.svd"}, &got, &why) ? "taken" : why, "a.svd is larger than blit takes out of an archive");
    check("not a pack", pack_extract("<html>Not found, and more than 22 bytes of it</html>", {"a.svd"}, &got, &why) ? "taken" : why, "no zip directory at its end");
    if (!failed) std::printf("packs: all passed\n");
    return failed != 0;
}
