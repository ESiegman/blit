#include "windowshost.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <set>

#include "base64.hpp"
#include "fsio.hpp"
#include "safewrite.hpp"

namespace blit {

namespace {

bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

// The bootstrap, in PowerShell (5.1's: the one that is always there). What
// it reads and writes is bytes, on the streams themselves: PowerShell's own
// input and output are text. Its input is opened anew from its handle: the
// stream [Console] gives waits for the input's end where sshd is at the
// other end of it. The other agents in the folder, older blits', go once a
// day has passed since they were used (one that runs cannot be deleted
// there). The agent is given this program's input and output, and waited
// for.
constexpr std::string_view kScript =
    "$ProgressPreference='SilentlyContinue';$ErrorActionPreference='Stop';"
    "try{$h=[Console].Assembly.GetType('Microsoft.Win32.Win32Native').GetMethod('GetStdHandle',[Reflection.BindingFlags]'NonPublic,Static').Invoke($null,@(-10));"
    "$i=New-Object IO.FileStream((New-Object Microsoft.Win32.SafeHandles.SafeFileHandle($h,$false)),'Read',1,$false)}"
    "catch{$i=[Console]::OpenStandardInput()};$o=[Console]::OpenStandardOutput();"
    "function S($t){$b=[Text.Encoding]::UTF8.GetBytes($t+\"`n\");$o.Write($b,0,$b.Length);$o.Flush()}"
    "function L{$s='';while(($c=$i.ReadByte()) -ne 10){if($c -lt 0){exit 1};$s+=[char]$c};$s}"
    "try{$d=@DIR@;S('BLIT-DIR /'+$d.Replace('\\','/'));S 'BLIT Windows x86_64';"
    "$f,$r=(L).Split(' ');$e=\"$d\\$f\";if($r){[IO.File]::Delete($e)}"
    "if([IO.File]::Exists($e)){try{[IO.File]::SetLastWriteTime($e,(Get-Date))}catch{};S 'BLIT-HAVE'}"
    "else{S 'BLIT-NEED';$n,$h=(L).Split(' ');$n=[int]$n;[void][IO.Directory]::CreateDirectory($d);$t=\"$e.$PID\";"
    "$w=[IO.File]::Create($t);$a=[Security.Cryptography.SHA256]::Create();$b=New-Object byte[] 65536;"
    "while($n -gt 0){$k=$i.Read($b,0,[Math]::Min($n,65536));if($k -le 0){break};$w.Write($b,0,$k);[void]$a.TransformBlock($b,0,$k,$b,0);$n-=$k}"
    "$w.Close();[void]$a.TransformFinalBlock($b,0,0);"
    "if($n -or [BitConverter]::ToString($a.Hash).Replace('-','') -ne $h){[IO.File]::Delete($t);throw 'the copy was cut short'};"
    "[IO.File]::Move($t,$e)}"
    "foreach($x in [IO.Directory]::GetFiles($d,'blit-agent-*')){if($x -ne $e -and [IO.File]::GetLastWriteTime($x) -lt (Get-Date).AddDays(-1)){try{[IO.File]::Delete($x)}catch{}}}"
    "S 'BLIT-START';$s=New-Object Diagnostics.ProcessStartInfo $e,'--attach';$s.UseShellExecute=$false;"
    "$q=[Diagnostics.Process]::Start($s);$q.WaitForExit();exit $q.ExitCode"
    "}catch{[Console]::Error.WriteLine('blit: '+$_.Exception.Message);S 'BLIT-FAILED';exit 1}";

std::string utf16(std::string_view s) {
    std::string out;
    auto put = [&](u32 v) { out += static_cast<char>(v & 0xFF), out += static_cast<char>(v >> 8 & 0xFF); };
    for (size_t i = 0; i < s.size();) {
        u32 c = static_cast<u8>(s[i]);
        size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (n > 1) c &= 0x7Fu >> n;
        for (size_t k = 1; k < n && i + k < s.size(); ++k) c = c << 6 | (static_cast<u8>(s[i + k]) & 0x3Fu);
        i += n;
        if (c < 0x10000) put(c);
        else put(0xD800 + ((c - 0x10000) >> 10)), put(0xDC00 + ((c - 0x10000) & 0x3FF));
    }
    return out;
}

std::string word(std::string_view s) {  // PowerShell's, as it is
    std::string out = "'";
    for (const char c : s) out += c == '\'' ? std::string("''") : std::string(1, c);
    return out + "'";
}

std::mutex known_mu;
std::string known_file() {
    const std::string d = blit_state_dir();
    return d.empty() ? d : d + "/windows-hosts";
}
// (The file read when first asked; known_mu held.)
std::set<std::string>& known() {
    static std::set<std::string> all = [] {
        std::set<std::string> s;
        std::ifstream f(known_file());
        for (std::string l; std::getline(f, l);)
            if (!l.empty()) s.insert(l);
        return s;
    }();
    return all;
}

}  // namespace

bool windows_system(std::string_view system) {
    for (const std::string_view s : {"Windows ", "MINGW", "MSYS_NT", "CYGWIN_NT"})
        if (system.starts_with(s)) return true;
    return false;
}

std::string windows_bootstrap(const std::string& dir) {
    std::string d = "$env:LOCALAPPDATA+'\\blit'";
    if (!dir.empty() && dir.find('\n') == std::string::npos) {
        const std::string whole = windows_native(windows_path(dir));
        std::string rest = dir.starts_with("~/") ? dir.substr(2) : dir;
        std::ranges::replace(rest, '/', '\\');
        d = whole.size() > 2 && whole[1] == ':' ? word(whole) : "$HOME+" + word("\\" + rest);
    }
    std::string s(kScript);
    s.replace(s.find("@DIR@"), 5, d);
    return "powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -InputFormat None -OutputFormat Text -EncodedCommand " + to_base64(utf16(s));
}

bool windows_host(const std::string& host) {
    std::lock_guard lock(known_mu);
    return known().contains(host);
}

std::vector<std::string> windows_hosts() {
    std::lock_guard lock(known_mu);
    return {known().begin(), known().end()};
}

void windows_host_note(const std::string& host, bool is) {
    std::lock_guard lock(known_mu);
    if (is ? !known().insert(host).second : known().erase(host) == 0) return;
    std::string all;
    for (const std::string& h : known()) all += h + "\n";
    if (const std::string file = known_file(); !file.empty()) safe_write(file, all, nullptr);
}

std::string windows_path(std::string_view path) {
    if (windows_folder(path)) path.remove_prefix(1);  // (its drive's letter a capital, as blit has it: a server may say /c:/x)
    const bool drive = path.size() >= 2 && letter(path[0]) && path[1] == ':' && (path.size() == 2 || path[2] == '\\' || path[2] == '/');
    if (!drive && !path.starts_with("\\\\")) return std::string(path);
    std::string p(path);
    std::ranges::replace(p, '\\', '/');
    if (!drive) return p;
    p[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(p[0])));
    return "/" + p;
}

std::string wsl_mounted(std::string_view path) {
    if (!windows_folder(path)) return {};
    return std::string("/mnt/") + static_cast<char>(std::tolower(static_cast<unsigned char>(path[1]))) + std::string(path.substr(3));
}

bool windows_folder(std::string_view dir) { return dir.size() >= 3 && dir[0] == '/' && letter(dir[1]) && dir[2] == ':' && (dir.size() == 3 || dir[3] == '/'); }

std::string windows_line(std::string_view line, size_t* at) {
    // A drive's letter that begins a word ("C:", or "/C:" as blit gave it),
    // then a slash. The path goes on to a character no file's name has, a
    // compiler's "(12" after it, or another drive's: its spaces ("C:\Program
    // Files (x86)\x.h") cannot be told from the words after it, in which a
    // backslash is as rare as it does no harm to turn.
    std::string out;
    out.reserve(line.size() + 8);
    const size_t was = at ? *at : 0;
    auto drive = [&](size_t d) {
        return d + 2 < line.size() && letter(line[d]) && line[d + 1] == ':' && (line[d + 2] == '\\' || line[d + 2] == '/') &&
               (d == 0 || std::string_view(" \t\"'`([<=,;/").find(line[d - 1]) != std::string_view::npos);
    };
    for (size_t i = 0; i < line.size();) {
        const bool slash = line[i] == '/' && drive(i + 1) && (i == 0 || line[i - 1] != '/');
        const size_t d = i + (slash ? 1 : 0);
        if (!drive(d) || (d && line[d - 1] == '/' && !slash)) {
            out += line[i++];
            continue;
        }
        size_t e = d + 2;
        int open = 0;
        for (; e < line.size() && !drive(e); ++e) {
            const char c = line[e];
            if (c == '(' && e + 1 < line.size() && line[e + 1] >= '0' && line[e + 1] <= '9') break;
            if (c == '(') ++open;
            else if (c == ')' && --open < 0) break;
            else if (std::string_view("\t\"'`<>|*?:[]").find(c) != std::string_view::npos) break;
        }
        if (!slash && at && was >= i) ++*at;
        out += windows_path(line.substr(d, e - d));
        i = e;
    }
    return out;
}

std::string windows_native(std::string_view path) {
    if (path.size() < 3 || path[0] != '/' || !letter(path[1]) || path[2] != ':') return std::string(path);
    std::string p(path.substr(1));
    std::ranges::replace(p, '/', '\\');
    if (p.size() == 2) p += '\\';
    return p;
}

bool powershell_aside(std::string_view line) { return line.starts_with("#< CLIXML") || line.starts_with("<Objs Version="); }

std::string windows_text(std::string_view said) {
    // (UTF-16 with no mark of it: its plain letters are each followed by a zero.)
    if (said.starts_with("\xFF\xFE")) said.remove_prefix(2);
    else if (said.find('\0') == std::string_view::npos) return std::string(said);
    std::string out;
    for (size_t i = 0; i + 1 < said.size(); i += 2) {
        u32 c = static_cast<u32>(static_cast<u8>(said[i])) | static_cast<u32>(static_cast<u8>(said[i + 1])) << 8;
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < said.size()) {
            const u32 low = static_cast<u32>(static_cast<u8>(said[i + 2])) | static_cast<u32>(static_cast<u8>(said[i + 3])) << 8;
            c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
            i += 2;
        }
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) out += static_cast<char>(0xC0 | c >> 6), out += static_cast<char>(0x80 | (c & 0x3F));
        else if (c < 0x10000) out += static_cast<char>(0xE0 | c >> 12), out += static_cast<char>(0x80 | (c >> 6 & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
        else out += static_cast<char>(0xF0 | (c >> 18 & 7)), out += static_cast<char>(0x80 | (c >> 12 & 0x3F)), out += static_cast<char>(0x80 | (c >> 6 & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
    }
    return out;
}

std::vector<WslDistro> wsl_list_parse(std::string_view said) {
    const std::string text = windows_text(said);
    std::vector<WslDistro> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string_view l = std::string_view(text).substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (l.empty()) continue;
        // "* Ubuntu    Running    2": a mark, a name, a state (words, in the
        // system's language), and last the version. (The first line names
        // the columns; with no distribution there, a sentence says so.)
        const size_t last = l.rfind(' ');
        const std::string_view version = last == std::string_view::npos ? l : l.substr(last + 1);
        if (version != "1" && version != "2") continue;
        WslDistro d;
        d.version = version[0] - '0';
        l = l.substr(0, last);
        d.usual = l.starts_with('*');
        if (d.usual) l.remove_prefix(1);
        while (!l.empty() && l.front() == ' ') l.remove_prefix(1);
        const size_t end = l.find(' ');
        d.name = l.substr(0, end);
        std::string_view state = end == std::string_view::npos ? std::string_view() : l.substr(end);
        while (!state.empty() && state.front() == ' ') state.remove_prefix(1);
        while (!state.empty() && state.back() == ' ') state.remove_suffix(1);
        d.state = state;
        // (What Docker Desktop keeps for itself: no system to work in.)
        if (!d.name.empty() && !d.name.starts_with("docker-desktop")) out.push_back(std::move(d));
    }
    return out;
}

}  // namespace blit
