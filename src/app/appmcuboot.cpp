// MCUboot (mcuboot.hpp). "Sign the image (MCUboot)…" runs imgtool sign on
// the board's image, its command line guessed from the project (the key
// there, the image beside the ELF) and shown to change before it runs, then
// shows the signed image. "Show an MCUboot image…" reads one: its version,
// sizes, flags and TLVs, its hash checked here and, with imgtool and a key
// in the project, its signature by imgtool verify. "Read the MCUboot slots
// from the board…" reads the two slots' headers and trailers (through the
// session while the board is stopped, else OpenOCD, or esptool for an
// ESP32) and says what is in each and what MCUboot does at the next reset.

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "appfwimage.hpp"
#include "strutil.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "mcuboot.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "shell.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string byte_text(u8 v, bool flag) {
    if (v == 0xFF) return "unset";
    if (flag && v == 0x01) return "set";
    char b[8];
    std::snprintf(b, sizeof b, "0x%02x", v);
    return b;
}

// "0x08020000 0x08080000 0x60000" (hex or decimal): the slots' addresses and size.
bool slots_read(const std::string& s, u64* a, u64* b, u64* size) {
    char* end = nullptr;
    const char* p = s.c_str();
    u64* outs[3] = {a, b, size};
    for (u64* o : outs) {
        while (*p == ' ' || *p == ',') ++p;
        *o = std::strtoull(p, &end, 0);
        if (end == p) return false;
        p = end;
    }
    return *size >= kMcubootTrailerTail;
}

}  // namespace

// The project's signing key (a .pem; the first found), "" if none.
std::string FwImageFeature::mcuboot_key() {
    const std::string* root = workspace_.open_folder();
    if (!root) return {};
    for (const std::string& f : files_under(*root, {".pem"}, 4, 20))
        if (leaf(f).find("cert") == std::string::npos) return f;
    return {};
}

namespace {

// imgtool's layout from the folder's build (Zephyr's, with sysbuild's
// image folders; NCS's partition manager).
McubootLayout mcuboot_build_layout(const std::string& root) {
    if (root.empty()) return {};
    std::vector<std::string> dirs = {root + "/build/zephyr"};
    for (const FsEntry& e : fs_list(root + "/build"))
        if (e.dir && e.name != "zephyr" && e.name != "mcuboot" && e.name[0] != '.') dirs.push_back(root + "/build/" + e.name + "/zephyr");
    std::string pm;
    fs_read(root + "/build/pm.config", &pm, 1u << 20);
    for (const std::string& d : dirs) {
        std::string dts, config;
        if (!fs_read(d + "/zephyr.dts", &dts, 8u << 20)) continue;
        fs_read(d + "/.config", &config, 4u << 20);
        return mcuboot_layout(dts, config, pm);
    }
    return mcuboot_layout({}, {}, pm);
}

// The key a typed imgtool line signs with (--key or -k), if it is one of
// MCUboot's sample keys: its name, else "".
std::string mcuboot_typed_sample_key(const std::string& root, const std::string& cmd) {
    const std::vector<std::string> words = command_words(cmd);
    for (size_t i = 0; i < words.size(); ++i) {
        std::string path;
        if (words[i].starts_with("--key=")) path = words[i].substr(6);
        else if ((words[i] == "--key" || words[i] == "-k") && i + 1 < words.size()) path = words[i + 1];
        else continue;
        if (!path.empty() && path[0] != '/') path = (root.empty() ? std::string(".") : root) + "/" + path;
        std::string pem;
        if (!fs_read(path, &pem, 64u << 10)) return {};
        return mcuboot_sample_key(pem);
    }
    return {};
}

}  // namespace

void FwImageFeature::mcuboot_sign() {
    std::string root = workspace_.build_root();
    if (root.empty() && workspace_.open_folder()) root = *workspace_.open_folder();
    std::string typed = mcuboot_sign_cmd_;
    if (typed.empty()) {
        std::string image = board_image();
        if (image.ends_with(".elf") || image.ends_with(".axf")) {
            const std::string stem = image.substr(0, image.rfind('.'));
            image = fs_kind(stem + ".bin") == 1 ? stem + ".bin" : fs_kind(stem + ".hex") == 1 ? stem + ".hex" : stem + ".bin";
        }
        if (image.empty()) image = "build/app.bin";
        if (!root.empty() && image.starts_with(root + "/")) image = image.substr(root.size() + 1);
        std::string key = mcuboot_key();
        if (!root.empty() && key.starts_with(root + "/")) key = key.substr(root.size() + 1);
        if (key.empty()) key = "root-ec-p256.pem";
        const size_t dot = image.rfind('.');
        const std::string out = dot == std::string::npos || dot < image.rfind('/') + 1 ? image + ".signed" : image.substr(0, dot) + ".signed" + image.substr(dot);
        // (The slot's size, the header's and the alignment as the build's
        // bootloader has them: a wrong slot size puts the trailer where
        // MCUboot does not look, so it never swaps the image in. Nothing
        // says: left for the user to type, not guessed.)
        const McubootLayout l = mcuboot_build_layout(root);
        typed = "imgtool sign --key " + sh_word(key) + " --header-size " + (l.header_size.empty() ? std::string("0x200") : sh_word(l.header_size)) + " --pad-header --align " +
                (l.align.empty() ? std::string("4") : sh_word(l.align)) + " --version 1.0.0 --slot-size " + (l.slot_size.empty() ? std::string("<slot-size>") : sh_word(l.slot_size)) + " " + sh_word(image) + " " + sh_word(out);
    }
    // (MCUboot's sample key, whose private half is in its repository for
    // anyone: said in the question, as an image signed with it is one
    // anyone could have signed.)
    std::string prompt = "Sign with (Enter runs it; imgtool keygen -k root-ec-p256.pem -t ecdsa-p256 makes a key)";
    if (const std::string sample = mcuboot_typed_sample_key(root, typed); !sample.empty())
        prompt = "Sign with: the key is MCUboot's sample " + sample + ", which anyone can sign with (imgtool keygen -k my-key.pem -t ecdsa-p256 makes one of your own)";
    status_.ask(prompt, typed, [this, root](const std::string& cmd) {
        if (cmd.empty()) return;
        if (cmd.find("<slot-size>") != std::string::npos)
            return status_.notify("Type the slot's size in place of <slot-size>: the build did not say it (zephyr.dts's slot0_partition, or the partition table's)", 1);
        if (const std::string sample = mcuboot_typed_sample_key(root, cmd); !sample.empty())
            status_.notify("Signing with MCUboot's sample key " + sample + ": its private half is public, so a board that trusts it boots anyone's image", 1);
        mcuboot_sign_cmd_ = cmd;
        std::string out;
        if (const std::vector<std::string> words = command_words(cmd); !words.empty()) out = words.back();  // (the signed image is the last)
        if (!out.empty() && out[0] != '/') out = (root.empty() ? std::string(".") : root) + "/" + out;
        tasks_.run_command(root.empty() ? std::string(".") : root, cmd, "Sign (MCUboot)", [this, out](int status) {
            if (status == 127) return status_.notify(not_installed("imgtool", ""), 1);
            if (status != 0) return status_.notify("imgtool could not sign the image: its output is in its tab", 1);
            mcuboot_show_file(out);
        });
    });
}

void FwImageFeature::mcuboot_pick() {
    const std::string* root = workspace_.open_folder();
    status_.ask_file("MCUboot image", root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (!p.empty()) mcuboot_show_file(full_path(p));
    });
}

void FwImageFeature::mcuboot_show_file(const std::string& path) {
    std::string bytes;
    if (!fs_read(path, &bytes, 64u << 20)) return status_.notify("Cannot read " + path, 1);
    if (path.ends_with(".hex")) return status_.notify("Show the signed .bin: an Intel HEX image is read by imgtool verify, not here", 1);
    const McubootImage img = mcuboot_image(bytes);
    panels_.open_page("MCUboot: " + leaf(path), mcuboot_markdown(img, leaf(path)));
    bool signed_ = false;
    for (const McubootTlv& t : img.tlvs) signed_ |= t.type >= 0x20 && t.type <= 0x25;
    const std::string key = mcuboot_key();
    if (!img.ok || !signed_ || key.empty()) return;
    // (the signature: imgtool's to check, with the project's key)
    const std::string* root = workspace_.open_folder();
    tasks_.host_run({}, {"imgtool", "verify", "-k", key, path}, root ? *root : std::string(), [this, path, key](int code, const std::string& out, const std::string& err) {
        if (code == -1 || code == 127) return;  // (no imgtool: the page says it is not checked)
        std::string said = out + err;
        while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
        if (const size_t nl = said.rfind('\n'); nl != std::string::npos) said = said.substr(nl + 1);
        if (code == 0) status_.notify("imgtool verify: " + leaf(path) + " is signed with " + leaf(key) + (said.empty() ? std::string() : " (" + said + ")"));
        else status_.notify("imgtool verify: " + leaf(path) + " is not signed with " + leaf(key) + (said.empty() ? std::string() : ": " + said), 1);
    });
}

void FwImageFeature::mcuboot_slots() {
    std::string typed = mcuboot_slots_;
    if (typed.empty()) typed = "0x08020000 0x08080000 0x60000";
    status_.ask("The slots: primary's address, secondary's, their size", typed, [this](const std::string& s) {
        u64 a = 0, b = 0, size = 0;
        if (!slots_read(s, &a, &b, &size)) return status_.notify("Not the slots: type the primary slot's address, the secondary's and their size (0x08020000 0x08080000 0x60000)", 1);
        mcuboot_slots_ = s;
        mcuboot_slots_read(a, b, size);
    });
}

// The four pieces (each slot's header, and its trailer's end) read, then shown.
void FwImageFeature::mcuboot_slots_read(u64 a, u64 b, u64 size) {
    // (Each its address and its length.)
    const std::vector<std::pair<u64, u64>> pieces = {{a, 32}, {a + size - kMcubootTrailerTail, kMcubootTrailerTail}, {b, 32}, {b + size - kMcubootTrailerTail, kMcubootTrailerTail}};
    const std::string* const folder = workspace_.open_folder();
    const u32 align = folder && !is_remote(*folder) ? static_cast<u32>(std::strtoul(mcuboot_build_layout(*folder).align.c_str(), nullptr, 10)) : 0;
    auto show = [this, a, b, size, align](std::vector<std::string> got) {
        if (got.size() != 4) return;
        const McubootImage pi = mcuboot_image(got[0], false), si = mcuboot_image(got[2], false);
        const McubootTrailer pt = mcuboot_trailer(got[1], align), st = mcuboot_trailer(got[3], align);
        std::string md = "# MCUboot's slots\n\n" + mcuboot_swap_text(mcuboot_swap_type(pt, st)) + "\n\n";
        md += "| Slot | Address | Image | Size | Flags | Trailer | image_ok | copy_done |\n|---|---|---|---|---|---|---|---|\n";
        auto row = [&](const char* name, u64 at, const McubootImage& img, const McubootTrailer& t) {
            md += std::string("| ") + name + " | " + hex_u64(at) + " | " + (img.ok ? img.version() : img.problem) + " | " + (img.ok ? std::to_string(img.img_size) : std::string()) + " | " +
                  (img.ok ? mcuboot_flags(img.flags) : std::string()) + " | " + (t.magic ? "good magic" : t.magic_erased ? "erased" : "unknown magic") + " | " + byte_text(t.image_ok, true) +
                  " | " + byte_text(t.copy_done, true) + " |\n";
        };
        row("primary", a, pi, pt);
        row("secondary", b, si, st);
        md += "\nEach slot is " + hex_u64(size) + " bytes; its trailer is read from its last " + std::to_string(kMcubootTrailerTail) + ", a field in every " + std::to_string(pt.align) +
              (st.align == pt.align ? std::string() : " (the primary's) and " + std::to_string(st.align) + " (the secondary's)") + " (MCUboot's BOOT_MAX_ALIGN).\n";
        panels_.open_page("MCUboot slots", md);
    };
    if (debug_.board_stopped()) {
        auto got = std::make_shared<std::vector<std::string>>();
        auto next = std::make_shared<std::function<void(size_t)>>();
        *next = [this, pieces, got, show, self = std::weak_ptr<std::function<void(size_t)>>(next)](size_t i) {
            if (i >= pieces.size()) return show(*got);
            debug_.read_memory(pieces[i].first, pieces[i].second, [this, i, got, more = self.lock(), at = pieces[i].first](std::string bytes, u64) {
                if (bytes.empty()) return status_.notify("The board's memory at " + hex_u64(at) + " could not be read", 1);
                got->push_back(std::move(bytes));
                if (more) (*more)(i + 1);
            });
        };
        (*next)(0);
        return;
    }
    const BuildTask* c = build_.board_config();
    if (!c) return status_.notify("Reading the slots needs a run configuration with a board (or the board stopped in a session)", 1);
    probe_located(tasks_, c->board, workspace_.build_root(), [this, pieces, show](const Board& bd) { mcuboot_slots_dump(bd, pieces, show); });
}

// The slots' ends read from the board's flash, by its tool, then `show`.
void FwImageFeature::mcuboot_slots_dump(const Board& bd, const std::vector<std::pair<u64, u64>>& pieces, const std::function<void(std::vector<std::string>)>& show) {
    std::string chip = bd.chip;
    for (char& ch : chip) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    std::erase(chip, '-');
    const std::string dir = cache_dir() + "/mcuboot";
    std::string why;
    if (cache_dir().empty() || !fs_mkdirs(dir, &why)) return status_.notify("Nowhere to keep the slots read", 1);
    std::vector<std::string> files;
    for (size_t i = 0; i < pieces.size(); ++i) files.push_back(dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(i) + ".bin");
    std::string cmd;
    if (chip.starts_with("esp32")) {
        cmd = "if command -v esptool >/dev/null 2>&1; then E=esptool; else E=esptool.py; fi";
        for (size_t i = 0; i < pieces.size(); ++i)
            cmd += (i ? " && " : "; ") + std::string("\"$E\" --chip ") + sh_word(chip) + (bd.port.empty() ? std::string() : " -p " + sh_word(bd.port)) + " read_flash " +
                   hex_u64(pieces[i].first) + " " + std::to_string(pieces[i].second) + " " + sh_word(files[i]);
    } else {
        const std::string board = openocd_line(bd);
        if (board.empty())
            return status_.notify("Reading the slots needs the board stopped in a session (F5, then F6), or OpenOCD's interface and target for it (flash.interface, flash.target)", 1);
        cmd = "openocd -c 'gdb_port disabled' -c 'tcl_port disabled' -c 'telnet_port disabled'" + board + " -c init";
        for (size_t i = 0; i < pieces.size(); ++i) cmd += " -c " + sh_word("dump_image " + files[i] + " " + hex_u64(pieces[i].first) + " " + std::to_string(pieces[i].second));
        cmd += " -c shutdown";
    }
    for (const std::string& f : files) ::unlink(f.c_str());
    std::string root = workspace_.build_root();
    if (root.empty() && workspace_.open_folder()) root = *workspace_.open_folder();
    device_run(devices_, tasks_, status_, board_claim(bd, root, "reading the MCUboot slots"), root.empty() ? dir : root, cmd, "Read the MCUboot slots", DeviceAfter::kAsWas, [this, files, show](int status) {
        std::vector<std::string> got;
        for (const std::string& f : files) {
            std::string bytes;
            if (fs_read(f, &bytes)) got.push_back(std::move(bytes));
        }
        if (status != 0 || got.size() != files.size()) return status_.notify("The slots could not be read: the output is in its tab", 1);
        show(std::move(got));
    });
}

}  // namespace blit
