// `blit --shader-run`: the program a shader being tried runs in
// (shaderbox.hpp says what it is asked and answers). It ends with its
// stdin, and, should it be waiting for a shader that never ends then, as
// soon as the blit that started it is gone.
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>
#include <vector>

#include "fsio.hpp"
#include "shaderbox.hpp"
#include "shadergpu.h"
#include "strutil.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

void say(std::initializer_list<std::string> fields) {
    std::string line;
    for (const std::string& f : fields) line += (line.empty() ? "" : "\t") + shader_field(f);
    line += '\n';
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fflush(stdout);
}

// A file mapped, to be read or drawn into.
struct Mapped {
    u8* at = nullptr;
    size_t size = 0;
    void open(const std::string& path, size_t bytes, bool write) {
        close();
        const int fd = ::open(path.c_str(), (write ? O_RDWR : O_RDONLY) | O_CLOEXEC);
        struct stat st {};
        if (fd >= 0 && ::fstat(fd, &st) == 0 && bytes && static_cast<size_t>(st.st_size) >= bytes) {
            void* const p = ::mmap(nullptr, bytes, write ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0);
            if (p != MAP_FAILED) at = static_cast<u8*>(p), size = bytes;
        }
        if (fd >= 0) ::close(fd);
    }
    void close() {
        if (at) ::munmap(at, size);
        at = nullptr, size = 0;
    }
};

u64 micros() {
    timespec t{};
    ::clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<u64>(t.tv_sec) * 1'000'000 + static_cast<u64>(t.tv_nsec) / 1000;
}

void tell(void*, const BlitShaderInput* in) {
    const std::string slot = std::to_string(in->slot), name = in->name ? in->name : "";
    if (in->kind == BLIT_SHADER_BLOCK) say({"block", slot, name});
    else if (in->kind == BLIT_SHADER_PICTURE) say({"picture", slot, name});
    else say({"value", slot, std::to_string(in->offset), std::string(1, in->type), std::to_string(in->count), name});
}

std::string from_hex(std::string_view s) {
    std::string out;
    const auto digit = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
    for (size_t i = 0; i + 1 < s.size(); i += 2) out += static_cast<char>(digit(s[i]) << 4 | digit(s[i + 1]));
    return out;
}

}  // namespace

int shader_run_main() {
    ::signal(SIGPIPE, SIG_IGN);
    thread_start([parent = ::getppid()] {
        while (::getppid() == parent) ::sleep(1);
        ::_exit(1);
    }).detach();
    char why[8192] = "";
    BlitShaderGpu* const gpu = blit_shader_gpu_create(why, sizeof why);
    if (!gpu) return say({"none", why}), 1;
    say({"device", blit_shader_gpu_name(gpu)});
    Mapped shown;
    int w = 0, h = 0;
    char* line = nullptr;
    size_t room = 0;
    ssize_t n = 0;
    while ((n = ::getline(&line, &room, stdin)) > 0) {
        std::vector<std::string> f;
        for (const std::string_view part : str_split(str_trim_right(std::string_view(line, static_cast<size_t>(n)), "\n"), '\t')) f.push_back(shader_unfield(part));
        const auto number = [&](size_t i) { return i < f.size() ? std::atoi(f[i].c_str()) : 0; };
        why[0] = 0;
        if (f[0] == "load" && f.size() == 9) {
            std::string code;
            const u32 group[3] = {static_cast<u32>(number(4)), static_cast<u32>(number(5)), static_cast<u32>(number(6))};
            int ok = 0;
            if (!fs_read(f[8], &code, 64u << 20)) std::snprintf(why, sizeof why, "it could not be read");
            else ok = blit_shader_gpu_load(gpu, code.data(), code.size(), f[7].c_str(), f[3] == "c", group[0] ? group : nullptr, tell, nullptr, why, sizeof why);
            if (ok == 1) say({"loaded", f[1]});
            else if (ok < 0) return say({"lost", why}), 1;
            else say({"refused", f[1], why});
        } else if (f[0] == "size" && f.size() == 4) {
            w = number(1), h = number(2);
            if (w > 0 && h > 0) shown.open(f[3], static_cast<size_t>(w) * static_cast<size_t>(h) * 4, true);
        } else if (f[0] == "set" && f.size() == 4) {
            const std::string bytes = from_hex(f[3]);
            blit_shader_gpu_set(gpu, number(1), static_cast<u32>(number(2)), bytes.data(), static_cast<u32>(bytes.size()));
        } else if (f[0] == "image" && f.size() == 5) {
            Mapped from;
            const int iw = number(2), ih = number(3);
            if (iw > 0 && ih > 0) from.open(f[4], static_cast<size_t>(iw) * static_cast<size_t>(ih) * 4, false);
            if (from.at) blit_shader_gpu_picture(gpu, number(1), from.at, iw, ih);
            from.close();
        } else if (f[0] == "draw" && f.size() == 2) {
            const u64 began = micros();
            const int ok = shown.at ? blit_shader_gpu_draw(gpu, w, h, shown.at, why, sizeof why) : 0;
            if (ok == 1) say({"drew", f[1], std::to_string(micros() - began)});
            else if (ok < 0) return say({"lost", why}), 1;
            else say({"failed", f[1], shown.at ? why : "there is nowhere to draw"});
        }
    }
    std::free(line);
    shown.close();
    blit_shader_gpu_destroy(gpu);
    return 0;
}

}  // namespace blit
