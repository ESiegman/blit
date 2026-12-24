// The Windows agent's look at the machine (sample.cpp's figures), and its
// Recycle Bin (vfs.hpp's trash).
#include "native.hpp"
// (After windows.h.)
#include <aclapi.h>
#include <psapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <winternl.h>

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "programs.hpp"
#include "sample.hpp"
#include "vfs.hpp"

using namespace blit::win;

namespace {

struct Handle {
    HANDLE h = nullptr;
    ~Handle() {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    operator HANDLE() const { return h; }
    explicit operator bool() const { return h && h != INVALID_HANDLE_VALUE; }
};

blit::u64 of_time(const FILETIME& t) { return (static_cast<blit::u64>(t.dwHighDateTime) << 32 | t.dwLowDateTime) * 100; }  // (ns)

// One core's times, as NtQuerySystemInformation gives them (100 ns; the
// kernel's has the idle in it).
struct CoreTimes {
    LARGE_INTEGER idle, kernel, user, dpc, interrupt;
    ULONG interrupts, pad;
};
constexpr int kCoreTimes = 8, kCommandLine = 60;

BOOL CALLBACK one_page_file(void* to, ENUM_PAGE_FILE_INFORMATION* f, const wchar_t*) {
    auto* const s = static_cast<blit::MachineSample*>(to);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    s->swap_total += static_cast<blit::u64>(f->TotalSize) * si.dwPageSize;
    s->swap_used += static_cast<blit::u64>(f->TotalInUse) * si.dwPageSize;
    return TRUE;
}

// The user a token is of: its SID as text, and its name.
std::pair<std::wstring, std::string> user_of(HANDLE process) {
    Handle token;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token.h)) return {};
    alignas(TOKEN_USER) BYTE buf[512];
    DWORD n = 0;
    if (!GetTokenInformation(token, TokenUser, buf, sizeof buf, &n)) return {};
    const PSID sid = reinterpret_cast<TOKEN_USER*>(buf)->User.Sid;
    std::pair<std::wstring, std::string> out;
    if (wchar_t* text = nullptr; ConvertSidToStringSidW(sid, &text)) {
        out.first = text;
        LocalFree(text);
    }
    wchar_t name[256], domain[256];
    DWORD a = 256, b = 256;
    SID_NAME_USE use;
    if (LookupAccountSidW(nullptr, sid, name, &a, domain, &b, &use)) out.second = narrow(name);
    return out;
}

}  // namespace

namespace blit::win {

std::string home_folder() {
    wchar_t w[32768];
    const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", w, 32768);
    return n && n < 32768 ? posix_path({w, n}) : std::string();
}

std::string private_folder(const std::string& named) {
    std::wstring dir = native_path(named);
    if (named.empty()) {
        wchar_t w[32768];
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", w, 32768);
        if (!n || n >= 32768) return {};
        dir = std::wstring(w, n) + L"\\blit";
        CreateDirectoryW(dir.c_str(), nullptr);
        dir += L"\\run";
    }
    const std::wstring me = user_of(GetCurrentProcess()).first;
    if (me.empty()) return {};
    // Its owner this user, with rights for them and the system alone, none
    // taken from the folder it is in.
    const std::wstring rights = L"O:" + me + L"D:P(A;OICI;FA;;;" + me + L")(A;OICI;FA;;;SY)";
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(rights.c_str(), SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return {};
    const bool made = CreateDirectoryW(dir.c_str(), &sa) != 0;
    LocalFree(sa.lpSecurityDescriptor);
    if (made) return posix_path(dir);
    const DWORD at = GetFileAttributesW(dir.c_str());
    if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY) || (at & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
    // (One there already: as this made it, or it is not used.)
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetNamedSecurityInfoW(dir.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr, &sd) != ERROR_SUCCESS) return {};
    wchar_t* text = nullptr;
    const bool told = ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &text, nullptr);
    LocalFree(sd);
    if (!told) return {};
    const std::wstring got = text;
    LocalFree(text);
    // ("O:S-1-5-21-...D:P(A;OICI;FA;;;S-1-5-21-...)(A;OICI;FA;;;SY)", its
    // flags as Windows keeps them: "D:PAI".)
    size_t grants = 0;
    bool ours = got.starts_with(L"O:" + me) && got.contains(L"D:P");
    for (size_t i = got.find(L'('); i != std::wstring::npos; i = got.find(L'(', i + 1), ++grants) {
        const size_t end = got.find(L')', i);
        const std::wstring ace = got.substr(i, end == std::wstring::npos ? end : end - i);
        ours &= ace.ends_with(L";" + me) || ace.ends_with(L";SY");
    }
    return ours && grants ? posix_path(dir) : std::string();
}

bool peer_is_mine(int fd) {
    const DWORD pid = peer_of(fd);
    if (!pid) return true;  // (Windows does not say: the folder its socket is in lets no other user in)
    const Handle h{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    return h && user_of(h).first == user_of(GetCurrentProcess()).first;
}

std::string parent_name() {
    const Handle list{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    std::map<DWORD, std::pair<DWORD, std::string>> all;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL more = list ? Process32FirstW(list, &e) : FALSE; more; more = Process32NextW(list, &e)) all[e.th32ProcessID] = {e.th32ParentProcessID, narrow(e.szExeFile)};
    const auto it = all.find(all[GetCurrentProcessId()].first);
    std::string name = it != all.end() ? it->second.second : std::string();
    if (name.ends_with(".exe")) name.resize(name.size() - 4);
    return name;
}

}  // namespace blit::win

namespace blit {

bool windows_look(std::vector<std::pair<u64, u64>>* cores, std::map<i32, u64>* times, std::map<i32, MachineProc>* procs, MachineSample* s, std::string* why) {
    std::vector<CoreTimes> all(1024);
    ULONG got = 0;
    if (NtQuerySystemInformation(static_cast<SYSTEM_INFORMATION_CLASS>(kCoreTimes), all.data(), static_cast<ULONG>(all.size() * sizeof all[0]), &got) != 0)
        return *why = "Windows does not say what its processors do", false;
    all.resize(got / sizeof all[0]);
    for (const CoreTimes& c : all) {
        const u64 total = static_cast<u64>(c.kernel.QuadPart + c.user.QuadPart);
        cores->emplace_back(total - static_cast<u64>(c.idle.QuadPart), total);
    }
    PERFORMANCE_INFORMATION p{};
    p.cb = sizeof p;
    if (GetPerformanceInfo(&p, sizeof p)) {
        s->mem_total = static_cast<u64>(p.PhysicalTotal) * p.PageSize;
        s->mem_used = s->mem_total - std::min(s->mem_total, static_cast<u64>(p.PhysicalAvailable) * p.PageSize);
        s->mem_cached = std::min(s->mem_total - s->mem_used, static_cast<u64>(p.SystemCache) * p.PageSize);
    }
    EnumPageFilesW(one_page_file, s);
    for (double& l : s->load) l = -1;
    const Handle list{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL more = list ? Process32FirstW(list, &e) : FALSE; more; more = Process32NextW(list, &e)) {
        if (e.th32ProcessID == 0) continue;  // (what is idle)
        MachineProc m;
        m.pid = static_cast<i32>(e.th32ProcessID);
        m.command = narrow(e.szExeFile);
        // (Another user's, the system's: its name alone.)
        if (const Handle h{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)}) {
            FILETIME made, ended, kernel, user;
            if (GetProcessTimes(h, &made, &ended, &kernel, &user)) (*times)[m.pid] = of_time(kernel) + of_time(user);
            PROCESS_MEMORY_COUNTERS mem{};
            if (GetProcessMemoryInfo(h, &mem, sizeof mem)) m.rss = mem.WorkingSetSize;
        }
        procs->emplace(m.pid, std::move(m));
    }
    return true;
}

void windows_finish(MachineProc& m) {
    const Handle h{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(m.pid))};
    if (!h) return;
    m.user = user_of(h).second;
    alignas(UNICODE_STRING) static thread_local BYTE buf[65536 + 64];
    ULONG n = 0;
    if (NtQueryInformationProcess(h, static_cast<PROCESSINFOCLASS>(kCommandLine), buf, sizeof buf, &n) != 0) return;
    const auto* const line = reinterpret_cast<const UNICODE_STRING*>(buf);
    if (line->Length) m.command = narrow({line->Buffer, line->Length / 2uz}).substr(0, 300);
}

// ---------------------------------------------------------------- the Recycle Bin

namespace {

// What the shell says as it deletes: asked first whether the thing can go
// into the bin (a network drive's cannot, nor what is larger than it: then
// it is not deleted at all), and told after what it is called there.
struct Recycled final : IFileOperationProgressSink {
    std::wstring into;
    bool cannot = false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id != IID_IUnknown && id != IID_IFileOperationProgressSink) return *out = nullptr, E_NOINTERFACE;
        *out = this;
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }  // (on its maker's stack)
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem*) override {
        if (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) return S_OK;
        cannot = true;
        return E_ABORT;
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem* made) override {
        wchar_t* name = nullptr;
        if (made && SUCCEEDED(made->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
            into = name;
            CoTaskMemFree(name);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
};

template <class T>
struct Com {
    T* p = nullptr;
    ~Com() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
};

int recycle(const std::wstring& path, std::wstring* into) {
    Com<IFileOperation> op;
    Com<IShellItem> item;
    Recycled said;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, reinterpret_cast<void**>(&op.p));
    if (SUCCEEDED(hr)) hr = op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOFX_EARLYFAILURE | FOFX_RECYCLEONDELETE);
    if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_IShellItem, reinterpret_cast<void**>(&item.p));
    if (SUCCEEDED(hr)) hr = op->DeleteItem(item.p, &said);
    if (SUCCEEDED(hr)) hr = op->PerformOperations();
    BOOL aborted = FALSE;
    if (SUCCEEDED(hr)) hr = op->GetAnyOperationsAborted(&aborted);
    if (said.cannot) return EXDEV;
    if (FAILED(hr)) return HRESULT_FACILITY(hr) == FACILITY_WIN32 ? error_number(static_cast<DWORD>(HRESULT_CODE(hr))) : hr == E_NOTIMPL ? ENOSYS : EACCES;
    *into = said.into;
    return aborted ? EACCES : 0;
}

}  // namespace

int trash_freedesktop(const std::string& path, bool, std::string*, int*, std::string* into) {
    std::wstring p = native_path(path), went;
    if (p.starts_with(L"\\\\?\\")) p.erase(0, 4);  // (the shell takes no such name)
    // (Its calls are for the thread that made it: each trash has a new one's.)
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int why = recycle(p, &went);
    if (SUCCEEDED(com)) CoUninitialize();
    if (why == 0 && into) *into = posix_path(went);
    return why;
}

int trash_take_back(const std::string& into, const std::string& path) {
    const std::wstring from = native_path(into), to = native_path(path);
    if (GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES) return EEXIST;
    if (!MoveFileExW(from.c_str(), to.c_str(), 0)) return error_number(GetLastError());
    // (Its note there: $R1A2B3C.txt's is $I1A2B3C.txt.)
    if (const size_t name = from.rfind(L"\\$R"); name != std::wstring::npos) {
        std::wstring note = from;
        note[name + 2] = L'I';
        DeleteFileW(note.c_str());
    }
    return 0;
}

}  // namespace blit
