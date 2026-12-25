// The Windows agent's programs: pty.hpp's functions (what a terminal runs,
// what runs on pipes, how each is ended) as Windows has them. Each program is
// in a job of its own, which stands for a process group: what it starts ends
// with it. A terminal is a pseudoconsole.
//
// What blit asks for is written for sh. That is Git for Windows's here, with
// the tools beside it, and what is started has the environment of Visual
// Studio's command prompt too, where there is one: cl is on no PATH otherwise.
#include "programs.hpp"

#include "native.hpp"
#include "pty.hpp"

#include <fcntl.h>
#include <objbase.h>
#include <shlobj.h>
#include <wbemidl.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <condition_variable>
#include <csignal>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

int blit_fcntl(int fd, int what, int value);
int blit_close(int fd);
struct siginfo_t;

namespace blit {

using namespace win;

namespace {

// ---------------------------------------------------------------- names, words

bool same(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

std::string_view name_of(std::string_view variable) { return variable.substr(0, variable.find('=')); }

const char* value_of(const std::vector<std::string>& env, std::string_view name) {
    for (const std::string& e : env)
        if (same(name_of(e), name)) return e.c_str() + name.size() + 1;
    return nullptr;
}

void set(std::vector<std::string>& env, std::string_view name, std::string_view value) {
    std::erase_if(env, [&](const std::string& e) { return same(name_of(e), name); });
    env.push_back(std::format("{}={}", name, value));
}

bool is_file(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

constexpr const wchar_t* kEndings[] = {L".com", L".exe", L".bat", L".cmd"};

bool ends(std::wstring_view p, std::wstring_view with) { return p.size() >= with.size() && _wcsnicmp(p.data() + p.size() - with.size(), with.data(), with.size()) == 0; }
bool batch(const std::wstring& p) { return ends(p, L".bat") || ends(p, L".cmd"); }

// A program by a whole path, its ending (.exe) said or not: "" for none.
// (A name with none of them is a script, if it is there: `script`.)
std::wstring with_ending(const std::wstring& p, bool script) {
    for (const wchar_t* e : kEndings)
        if (ends(p, e) && is_file(p)) return p;
    for (const wchar_t* e : kEndings)
        if (is_file(p + e)) return p + e;
    return script && is_file(p) ? p : std::wstring();
}

std::wstring find(const std::string& name, const char* path) {
    if (name.find_first_of("/\\") != std::string::npos) return with_ending(native_path(name), true);
    // (A shell is Git's: System32's bash.exe is WSL's, another machine's.)
    if ((name == "sh" || name == "bash") && !git_folder().empty()) return with_ending(git_folder() + L"\\usr\\bin\\" + wide(name), false);
    std::string_view dirs = path ? path : "";
    while (!dirs.empty()) {
        const size_t semi = dirs.find(';');
        std::string_view d = dirs.substr(0, semi);
        if (d.size() >= 2 && d.front() == '"' && d.back() == '"') d = d.substr(1, d.size() - 2);
        if (!d.empty())
            if (std::wstring p = with_ending(native_path(std::string(d) + "/" + name), true); !p.empty()) return p;
        if (semi == std::string_view::npos) break;
        dirs.remove_prefix(semi + 1);
    }
    return {};
}

// A word of a command line, as the C runtime of Windows's programs takes
// them apart; and as Git for Windows's own programs do, which are Cygwin's
// kind (every quote and backslash with one before it, and nothing that would
// be spread as a file name's pattern left bare).
std::string quoted(std::string_view w, bool cygwin) {
    const std::string_view odd = cygwin ? " \t\n\r\v\f\\\"{'?*~[" : " \t\n\r\v\f\"";
    if (!w.empty() && w.find_first_of(odd) == std::string_view::npos) return std::string(w);
    std::string out = "\"";
    size_t slashes = 0;
    for (const char c : w) {
        if (cygwin) {
            if (c == '\\' || c == '"') out += '\\';
        } else if (c == '\\') {
            ++slashes;
        } else {
            if (c == '"') out.append(slashes + 1, '\\');
            slashes = 0;
        }
        out += c;
    }
    if (!cygwin) out.append(slashes, '\\');
    return out + '"';
}

// A batch file's word: cmd reads the line first, by rules of its own.
std::string quoted_batch(std::string_view w) {
    std::string out = "\"";
    size_t slashes = 0;
    for (const char c : w) {
        if (c == '\r' || c == '\n') continue;  // (a line's end cannot be said to it)
        if (c == '%') out += "%%cd:~,";        // (%cd:~,% is nothing: so no variable's name is read here)
        if (c == '"') out.append(slashes, '\\'), out += '"';
        slashes = c == '\\' ? slashes + 1 : 0;
        out += c;
    }
    return out.append(slashes, '\\') + '"';
}

// The program a script's first line names ("#!/usr/bin/env python3"): "" for none.
std::string interpreter(const std::wstring& file) {
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    char buf[256];
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf, &n, nullptr);
    CloseHandle(h);
    std::string_view l(buf, n);
    if (!l.starts_with("#!")) return {};
    l = l.substr(2, l.find_first_of("\r\n") - 2);
    std::string last;
    while (!l.empty()) {
        const size_t from = l.find_first_not_of(' ');
        if (from == std::string_view::npos) break;
        const size_t to = l.find(' ', from);
        std::string w(l.substr(from, to == std::string_view::npos ? to : to - from));
        l.remove_prefix(to == std::string_view::npos ? l.size() : to);
        w = w.substr(w.rfind('/') + 1);
        if (w == "env" || w.starts_with('-')) continue;
        last = w;
        break;
    }
    return last;
}

// ---------------------------------------------------------------- Visual Studio's environment

struct Studio {
    std::mutex mu;
    std::condition_variable cv;
    bool begun = false, done = false;
    std::vector<std::string> env;  // what its command prompt has that this process has not, PATH the folders before this one's
};
Studio& studio() {
    static Studio s;
    return s;
}

// What a program writes, for one asked here (vswhere, cmd): "" if it cannot be run.
std::string output_of(std::wstring line, const wchar_t* program) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE r = nullptr, w = nullptr;
    if (!CreatePipe(&r, &w, &sa, 0)) return {};
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    const HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul, si.hStdOutput = w, si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    const bool ok = CreateProcessW(program, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(w);
    CloseHandle(nul);
    std::string out;
    char buf[8192];
    for (DWORD n; ok && ReadFile(r, buf, sizeof buf, &n, nullptr) && n > 0;) out.append(buf, n);
    CloseHandle(r);
    if (ok) CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return out;
}

std::vector<std::string> studio_environment() {
    const std::vector<std::string> mine = own_environment();
    if (value_of(mine, "VCToolsInstallDir")) return {};  // (this process has it already)
    const char* const files = value_of(mine, "ProgramFiles(x86)");
    const char* const system = value_of(mine, "SystemRoot");
    if (!files || !system) return {};
    const std::wstring vswhere = wide(files) + L"\\Microsoft Visual Studio\\Installer\\vswhere.exe";
    if (!is_file(vswhere)) return {};
    std::string at = output_of(L"vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.CoreBuildTools -utf8 -property installationPath", vswhere.c_str());
    if (at.find_first_of("\r\n") != std::string::npos) at.resize(at.find_first_of("\r\n"));
    const std::wstring prompt = wide(at) + L"\\Common7\\Tools\\VsDevCmd.bat";
    if (at.empty() || !is_file(prompt)) return {};
    USHORT process = 0, native = 0;
    IsWow64Process2(GetCurrentProcess(), &process, &native);
    const std::wstring arch = native == IMAGE_FILE_MACHINE_ARM64 ? L"arm64" : L"amd64";
    const std::wstring cmd = wide(system) + L"\\System32\\cmd.exe";
    // (/u: its variables as UTF-16, whatever the console's code page.)
    const std::string said = output_of(L"cmd /d /u /s /c \"\"" + prompt + L"\" -no_logo -arch=" + arch + L" -host_arch=" + arch + L" >nul && set\"", cmd.c_str());
    std::wstring all(said.size() / 2, L'\0');
    std::memcpy(all.data(), said.data(), all.size() * 2);
    std::vector<std::string> out;
    for (size_t i = 0; i < all.size();) {
        size_t nl = all.find(L'\n', i);
        if (nl == std::wstring::npos) nl = all.size();
        std::string e = narrow(std::wstring_view(all).substr(i, nl - i));
        i = nl + 1;
        while (e.ends_with('\r')) e.pop_back();
        const std::string name(name_of(e));
        const char* const was = value_of(mine, name);
        if (name.empty() || name.size() == e.size() || same(name, "PROMPT") || (was && e.substr(name.size() + 1) == was)) continue;
        if (same(name, "PATH")) {  // (the folders it adds)
            std::string more;
            const std::string mine_all = std::string(";") + (was ? was : "") + ";";
            std::string_view v = std::string_view(e).substr(5);
            while (!v.empty()) {
                const std::string_view d = v.substr(0, v.find(';'));
                v.remove_prefix(std::min(v.size(), d.size() + 1));
                if (!d.empty() && mine_all.find(std::format(";{};", d)) == std::string::npos) more += std::string(d) + ";";
            }
            e = "PATH=" + more;
        }
        out.push_back(std::move(e));
    }
    return out;
}

// Those variables, `ms` waited for at most.
std::vector<std::string> studio_variables(int ms) {
    look_for_visual_studio();
    Studio& s = studio();
    std::unique_lock lock(s.mu);
    s.cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return s.done; });
    return s.done ? s.env : std::vector<std::string>();
}

// ---------------------------------------------------------------- the environment

// A program's environment: the connection's, what blit gives over it, and
// for all but a person's own shell (`tools`) what the first comment says:
// Git's tools ahead of Windows's own find and sort, and Visual Studio's
// ahead of Git's link.
std::vector<std::string> environment(const std::vector<std::string>* base, const std::vector<std::string>& env, bool tools, int studio_ms) {
    std::vector<std::string> out = merged_env(base, env);
    for (std::string& e : out) {
        const size_t name = name_of(e).size();
        if (name < e.size()) e = e.substr(0, name + 1) + native_word(std::string_view(e).substr(name + 1));
    }
    auto given = [&](std::string_view name) { return value_of(out, name) != nullptr; };
    if (!given("HOME"))
        if (const char* h = value_of(out, "USERPROFILE")) set(out, "HOME", posix_path(wide(h)).substr(1));
    if (!tools) return out;
    std::string path = value_of(out, "PATH") ? value_of(out, "PATH") : "";
    if (!git_folder().empty()) {
        const std::string usr = narrow(git_folder()) + "\\usr\\bin";
        const char* const root = value_of(out, "SystemRoot");
        std::string before, after = path;
        while (!after.empty()) {
            const std::string d = after.substr(0, after.find(';'));
            if (root && d.size() >= std::strlen(root) && same(std::string_view(d).substr(0, std::strlen(root)), root)) break;
            after.erase(0, std::min(after.size(), d.size() + 1));
            before += d + ";";
        }
        path = before + usr + ";" + after;
        // (What they are given is as it is to be: no /option of a Windows
        // program's taken for a path; and a file made for a while has a name
        // both kinds of program know.)
        set(out, "MSYS_NO_PATHCONV", "1");
        set(out, "MSYS2_ARG_CONV_EXCL", "*");
        set(out, "CHERE_INVOKING", "1");
        if (!given("MSYSTEM")) set(out, "MSYSTEM", "MINGW64");
        if (!given("TMPDIR"))
            if (const char* t = value_of(out, "TEMP")) set(out, "TMPDIR", posix_path(wide(t)).substr(1));
    }
    if (!given("VCToolsInstallDir"))
        for (const std::string& e : studio_variables(studio_ms)) {
            if (e.starts_with("PATH=")) path = e.substr(5) + path;
            else if (!given(name_of(e))) out.push_back(e);
        }
    set(out, "PATH", path);
    return out;
}

std::wstring environment_block(std::vector<std::string> env) {
    std::ranges::sort(env, [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    std::wstring out;
    for (const std::string& e : env) out += wide(e), out += L'\0';
    return out + L'\0';
}

// ---------------------------------------------------------------- starting

struct Program {
    std::mutex mu;
    HANDLE process = nullptr, job = nullptr, waiter = nullptr;
    HPCON console = nullptr;
    int out = -1, err = -1;
    DWORD pid = 0;
    bool exited = false;
    int status = 0, signalled = 0;
    ~Program() {
        if (waiter) UnregisterWaitEx(waiter, nullptr);
        if (process) CloseHandle(process);
        if (job) CloseHandle(job);
    }
    // The terminal gone: what still runs in it is told (it is what closing
    // a console window is), and what it wrote is read to its end.
    void hang_up() {
        HPCON c;
        {
            std::lock_guard lock(mu);
            c = std::exchange(console, nullptr);
        }
        if (c) ClosePseudoConsole(c);
    }
};
std::mutex programs_mu;
std::map<pid_t, std::shared_ptr<Program>> programs;

std::shared_ptr<Program> program(pid_t pid) {
    std::lock_guard lock(programs_mu);
    const auto it = programs.find(pid);
    return it == programs.end() ? nullptr : it->second;
}

void CALLBACK ended(void* p, BOOLEAN) {
    const std::unique_ptr<std::weak_ptr<Program>> weak(static_cast<std::weak_ptr<Program>*>(p));
    const std::shared_ptr<Program> g = weak->lock();
    if (!g) return;
    {
        std::lock_guard lock(g->mu);
        DWORD code = 0;
        GetExitCodeProcess(g->process, &code);
        g->status = static_cast<int>(code);
        g->exited = true;
    }
    program_ended();
    std::thread([g] {
        g->hang_up();
        // (Something it started may hold its pipes for ever, as the compiler's
        // mspdbsrv does: a second for what is still to come, and it is over.)
        Sleep(1000);
        for (const int fd : {g->out, g->err})
            if (fd >= 0) no_more_comes(fd);
    }).detach();
}

struct Line {
    std::wstring program, text;
};

// What is to be run: the program found, and its command line.
bool command_line(std::vector<std::string> argv, const char* path, Line* out, std::string* err) {
    if (argv.empty()) return *err = "nothing to run", false;
    const std::string name = argv[0].substr(argv[0].rfind('/') + 1);
    std::wstring p = find(argv[0], path);
    if (p.empty() && (name == "sh" || name == "bash")) return *err = "cannot run sh: it comes with Git for Windows, which is not installed there", false;
    if (p.empty()) return *err = "cannot find " + argv[0], errno = ENOENT, false;
    if (!ends(p, L".exe") && !ends(p, L".com") && !batch(p)) {
        const std::string by = interpreter(p);
        const std::wstring with = by.empty() ? std::wstring() : find(by, path);
        if (with.empty()) return *err = std::format("cannot run {}: {}", argv[0], by.empty() ? "it is not a program" : by + ", which it is for, is not installed there"), false;
        argv[0] = narrow(p);
        std::ranges::replace(argv[0], '\\', '/');
        argv.insert(argv.begin(), by);
        p = with;
    }
    const std::wstring git = git_folder().empty() ? L"" : git_folder() + L"\\usr\\bin\\";
    const bool cygwin = !git.empty() && p.size() > git.size() && _wcsnicmp(p.c_str(), git.c_str(), git.size()) == 0;
    std::string line;
    if (batch(p)) {
        line = std::format("cmd.exe /d /e:on /v:off /s /c \"{}", quoted_batch(narrow(p)));
        for (size_t i = 1; i < argv.size(); ++i) line += " " + quoted_batch(native_word(argv[i]));
        line += '"';
        wchar_t system[MAX_PATH];
        p = std::wstring(system, GetSystemDirectoryW(system, MAX_PATH)) + L"\\cmd.exe";
    } else {
        line = quoted(cygwin ? argv[0] : narrow(p), cygwin);
        const bool script = cygwin && (name == "sh" || name == "bash");
        for (size_t i = 1; i < argv.size(); ++i) line += " " + quoted(script ? native_script(argv[i]) : native_word(argv[i]), cygwin);
    }
    *out = {p, wide(line)};
    if (out->text.size() > 32766) return *err = std::format("cannot run {}: Windows takes no command longer than 32767 characters", argv[0]), false;
    return true;
}

std::wstring folder(const std::string& cwd, const std::vector<std::string>& env) {
    std::wstring f = native_path(cwd);
    if (f.starts_with(L"\\\\?\\")) f.erase(0, 4);
    if (f.empty() || (cwd == "/"))
        if (const char* h = value_of(env, "USERPROFILE")) f = wide(h);
    return f;
}

std::string why(DWORD e) { return std::strerror(error_number(e)); }

// The process itself: in a job of its own, with only the handles it is
// given. Its number, or -1.
pid_t start(const Line& line, const std::wstring& dir, const std::vector<std::string>& env, HPCON console, HANDLE in, HANDLE out, HANDLE er, std::shared_ptr<Program> g, DWORD* e) {
    SIZE_T n = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &n);
    std::vector<char> room(n);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;  // (with a console, none: not this process's own)
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &n);
    std::vector<HANDLE> given;
    if (console) {
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console, sizeof console, nullptr, nullptr);
    } else {
        si.StartupInfo.hStdInput = in, si.StartupInfo.hStdOutput = out, si.StartupInfo.hStdError = er;
        for (HANDLE h : {in, out, er})
            if (std::ranges::find(given, h) == given.end()) given.push_back(h);
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, given.data(), given.size() * sizeof(HANDLE), nullptr, nullptr);
    }
    std::wstring text = line.text, block = environment_block(env);
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(line.program.c_str(), text.data(), nullptr, nullptr, !console, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | (console ? 0 : CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP),
                                   block.data(), dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi);
    *e = GetLastError();
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (!ok) return -1;
    g->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;  // (what it leaves running when it ends goes on)
    SetInformationJobObject(g->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    AssignProcessToJobObject(g->job, pi.hProcess);
    g->process = pi.hProcess, g->pid = pi.dwProcessId, g->console = console;
    return static_cast<pid_t>(pi.dwProcessId);
}

// (Once its descriptors are known, so that its end finds them.)
void run(const std::shared_ptr<Program>& g) {
    {
        std::lock_guard lock(programs_mu);
        programs[static_cast<pid_t>(g->pid)] = g;
    }
    auto* const weak = new std::weak_ptr<Program>(g);
    if (!RegisterWaitForSingleObject(&g->waiter, g->process, ended, weak, INFINITE, WT_EXECUTEONLYONCE)) delete weak;
    // (Its one thread, begun suspended so that nothing it starts is outside its job.)
    using Resume = LONG(NTAPI*)(HANDLE);
    static const Resume resume = reinterpret_cast<Resume>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtResumeProcess")));
    resume(g->process);
}

const char* path_of(const std::vector<std::string>& env) { return value_of(env, "PATH"); }

bool runs_sh(const std::vector<std::string>& argv) {
    const std::string name = argv.empty() ? std::string() : argv[0].substr(argv[0].rfind('/') + 1);
    return name == "sh" || name == "bash";
}

constexpr int kNoWait = 0x02000000, kSetFl = 4;  // (posix.hpp's O_NONBLOCK, F_SETFL)

}  // namespace

// ---------------------------------------------------------------- pty.hpp's

std::string find_program(const std::string& name, const char* path) {
    const std::wstring p = find(name, path);
    return p.empty() ? std::string() : posix_path(p);
}

std::vector<std::string> merged_env(const std::vector<std::string>* base, std::span<const std::string> env) {
    std::vector<std::string> out;
    for (const std::string& e : base ? *base : own_environment())
        if (std::ranges::none_of(env, [&](const std::string& mine) { return same(name_of(mine), name_of(e)); })) out.push_back(e);
    out.insert(out.end(), env.begin(), env.end());
    return out;
}

bool pipe_spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, bool quiet, Piped* out, std::string* err,
                const std::vector<std::string>* base, bool /*session*/) {
    const std::vector<std::string> envs = environment(base, env, true, 0);
    Line line;
    if (!command_line(argv, path_of(envs), &line, err)) return false;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE in[2]{}, from[2]{}, er[2]{};
    bool ok = CreatePipe(&in[0], &in[1], &sa, 0) && CreatePipe(&from[0], &from[1], &sa, 1u << 16);
    if (quiet) er[1] = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    else ok = ok && CreatePipe(&er[0], &er[1], &sa, 1u << 16);
    for (HANDLE h : {in[1], from[0], er[0]})
        if (h) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
    auto g = std::make_shared<Program>();
    DWORD e = GetLastError();
    const pid_t pid = ok ? start(line, folder(cwd, envs), envs, nullptr, in[0], from[1], er[1], g, &e) : -1;
    for (HANDLE h : {in[0], from[1], er[1]})
        if (h) CloseHandle(h);
    if (pid < 0) {
        for (HANDLE h : {in[1], from[0], er[0]})
            if (h) CloseHandle(h);
        return *err = std::format("cannot run {}: {}", argv[0], why(e)), false;
    }
    out->pid = pid;
    out->in = adopt_pipes(nullptr, in[1]);
    out->out = g->out = adopt_pipes(from[0], nullptr);
    out->err = g->err = quiet ? -1 : adopt_pipes(er[0], nullptr);
    for (const int fd : {out->in, out->out, out->err})
        if (fd >= 0) blit_fcntl(fd, kSetFl, kNoWait);
    run(g);
    return true;
}

bool pty_spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, unsigned rows, unsigned cols, Pty* out, std::string* err,
               const std::vector<std::string>* base) {
    // (A task is run by sh, and waits for its tools; a person's own shell is as they have it.)
    const bool task = runs_sh(argv);
    const std::vector<std::string> envs = environment(base, env, task, 30'000);
    Line line;
    if (!command_line(argv, path_of(envs), &line, err)) return false;
    HANDLE in[2]{}, from[2]{};
    HPCON console = nullptr;
    if (!CreatePipe(&in[0], &in[1], nullptr, 0) || !CreatePipe(&from[0], &from[1], nullptr, 1u << 16)) return *err = "cannot make a pipe", false;
    const COORD size{static_cast<SHORT>(std::clamp(cols, 1u, 32000u)), static_cast<SHORT>(std::clamp(rows, 1u, 32000u))};
    const HRESULT hr = CreatePseudoConsole(size, in[0], from[1], 0, &console);
    CloseHandle(in[0]), CloseHandle(from[1]);
    auto g = std::make_shared<Program>();
    DWORD e = 0;
    const pid_t pid = SUCCEEDED(hr) ? start(line, folder(cwd, envs), envs, console, nullptr, nullptr, nullptr, g, &e) : -1;
    if (pid < 0) {
        // (Its output is let go of first: closing it waits until that is read.)
        CloseHandle(in[1]), CloseHandle(from[0]);
        if (SUCCEEDED(hr)) ClosePseudoConsole(console);
        return *err = SUCCEEDED(hr) ? std::format("cannot start {}: {}", argv[0], why(e)) : std::string("cannot open a pseudoconsole (Windows 10 1809 or newer has them)"), false;
    }
    out->pid = pid;
    out->fd = g->out = adopt_pipes(from[0], in[1]);
    blit_fcntl(out->fd, kSetFl, kNoWait);
    run(g);
    return true;
}

void pty_resize(int fd, unsigned rows, unsigned cols, unsigned, unsigned) {
    std::lock_guard all(programs_mu);
    for (const auto& [pid, g] : programs) {
        if (g->out != fd) continue;
        std::lock_guard lock(g->mu);
        if (g->console) ResizePseudoConsole(g->console, {static_cast<SHORT>(std::clamp(cols, 1u, 32000u)), static_cast<SHORT>(std::clamp(rows, 1u, 32000u))});
    }
}

// (Windows has no signals: a program on pipes is ended by any that ends one
// elsewhere, one in a terminal is hung up on first.)
void signal_group(pid_t pid, int sig, bool, int) {
    constexpr int kHup = 1, kInt = 2, kQuit = 3, kKill = 9, kTerm = 15;
    const std::shared_ptr<Program> g = program(pid);
    if (!g || (sig != kHup && sig != kInt && sig != kQuit && sig != kKill && sig != kTerm)) return;
    bool terminal;
    {
        std::lock_guard lock(g->mu);
        terminal = g->console != nullptr;
    }
    if (terminal && sig != kKill) {
        std::thread([g] { g->hang_up(); }).detach();
        return;
    }
    TerminateJobObject(g->job, static_cast<UINT>(128 + sig));
}

namespace win {

void look_for_visual_studio() {
    Studio& s = studio();
    std::lock_guard lock(s.mu);
    if (std::exchange(s.begun, true)) return;
    std::thread([&s] {
        std::vector<std::string> env = studio_environment();
        std::lock_guard done(s.mu);
        s.env = std::move(env);
        s.done = true;
        s.cv.notify_all();
    }).detach();
}

namespace {

// (WMI's Win32_Process.Create: the system starts it, as this user.)
bool start_by_system(const std::wstring& line, const std::wstring& dir) {
    bool ok = false;
    std::thread([&] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
        IWbemLocator* locator = nullptr;
        IWbemServices* wmi = nullptr;
        IWbemClassObject *cls = nullptr, *asked = nullptr, *in = nullptr, *out = nullptr;
        const BSTR ns = SysAllocString(L"ROOT\\CIMV2"), name = SysAllocString(L"Win32_Process"), method = SysAllocString(L"Create");
        if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void**>(&locator))) &&
            SUCCEEDED(locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &wmi)) &&
            SUCCEEDED(CoSetProxyBlanket(wmi, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE)) &&
            SUCCEEDED(wmi->GetObject(name, 0, nullptr, &cls, nullptr)) && SUCCEEDED(cls->GetMethod(method, 0, &asked, nullptr)) && SUCCEEDED(asked->SpawnInstance(0, &in))) {
            auto put = [&](const wchar_t* what, const std::wstring& v) {
                VARIANT x;
                VariantInit(&x);
                x.vt = VT_BSTR, x.bstrVal = SysAllocString(v.c_str());
                in->Put(what, 0, &x, 0);
                VariantClear(&x);
            };
            put(L"CommandLine", line);
            put(L"CurrentDirectory", dir);
            VARIANT rc;
            VariantInit(&rc);
            ok = SUCCEEDED(wmi->ExecMethod(name, method, 0, nullptr, in, &out, nullptr)) && out && SUCCEEDED(out->Get(L"ReturnValue", 0, &rc, nullptr, nullptr)) && rc.lVal == 0;
            VariantClear(&rc);
        }
        for (IUnknown* u : std::initializer_list<IUnknown*>{out, in, asked, cls, wmi, locator})
            if (u) u->Release();
        for (const BSTR b : {ns, name, method}) SysFreeString(b);
        CoUninitialize();
    }).join();
    return ok;
}

}  // namespace

bool start_apart(const std::vector<std::string>& argv, const std::vector<std::string>* base, std::string* err) {
    const std::vector<std::string> envs = environment(base, {}, false, 0);
    Line line;
    if (!command_line(argv, path_of(envs), &line, err)) return false;
    const std::wstring dir = folder("", envs);
    BOOL held = FALSE;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    IsProcessInJob(GetCurrentProcess(), nullptr, &held);
    const bool ends_with_job = held && (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits, sizeof limits, nullptr) ||
                                        !(limits.BasicLimitInformation.LimitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)));
    // (A job that does not end what is in it when it goes holds nothing back.)
    if (ends_with_job && limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) {
        if (start_by_system(line.text, dir)) return true;
        return *err = std::format("cannot start {} apart from the connection", argv[0]), false;
    }
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring block = environment_block(envs);
    const DWORD how = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT | (held && !ends_with_job ? CREATE_BREAKAWAY_FROM_JOB : 0);
    if (!CreateProcessW(line.program.c_str(), line.text.data(), nullptr, nullptr, FALSE, how, block.data(), dir.c_str(), &si, &pi))
        return *err = std::format("cannot run {}: {}", argv[0], why(GetLastError())), false;
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return true;
}

bool second_name(const std::string& program, const std::string& name) {
    const std::wstring to = native_path(name), from = native_path(program);
    if (is_file(to)) return true;
    return CreateHardLinkW(to.c_str(), from.c_str(), nullptr) || CopyFileW(from.c_str(), to.c_str(), TRUE);
}

}  // namespace win

}  // namespace blit

// ---------------------------------------------------------------- posix.hpp's of programs

int waitid(int, pid_t pid, siginfo_t* out, int) {
    struct Said {
        int code, status;
        pid_t pid;
    }* const said = reinterpret_cast<Said*>(out);
    const std::shared_ptr<blit::Program> g = blit::program(pid);
    if (!g) return errno = ECHILD, -1;
    std::lock_guard lock(g->mu);
    *said = {.code = 1, .status = g->status, .pid = g->exited ? pid : 0};
    return 0;
}

pid_t waitpid(pid_t pid, int*, int) {
    std::lock_guard all(blit::programs_mu);
    const auto it = blit::programs.find(pid);
    if (it == blit::programs.end()) return errno = ECHILD, -1;
    {
        std::lock_guard lock(it->second->mu);
        if (!it->second->exited) return 0;
    }
    blit::programs.erase(it);
    return pid;
}

pid_t tcgetpgrp(int fd) {
    std::lock_guard all(blit::programs_mu);
    for (const auto& [pid, g] : blit::programs) {
        if (g->out != fd) continue;
        struct {
            JOBOBJECT_BASIC_PROCESS_ID_LIST head;
            ULONG_PTR more[63];
        } list{};
        QueryInformationJobObject(g->job, JobObjectBasicProcessIdList, &list, sizeof list, nullptr);
        for (DWORD i = 0; i < list.head.NumberOfProcessIdsInList; ++i)
            if (list.head.ProcessIdList[i] != static_cast<ULONG_PTR>(pid)) return static_cast<pid_t>(list.head.ProcessIdList[i]);
        return pid;
    }
    return -1;
}
