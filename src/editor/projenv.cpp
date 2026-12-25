#include "projenv.hpp"

#include "trust.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>

#include "build.hpp"
#include "engine.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

struct Entry {
    ProjectEnv env;
    std::chrono::steady_clock::time_point asked;
    unsigned gen = 0;
    bool slow = false;  // (its setup's: waited for longer)
    std::string stamp;  // (its files as they were when it was asked: stamp())
    // One that failed (its shell timed out, its machine was not reached) is
    // asked again by the first to want it once a while has passed, what
    // there is given meanwhile.
    unsigned failed = 0;  // how often, one after another
    bool asking = true;
    std::chrono::steady_clock::time_point ended;
};

std::mutex g_mu;
std::map<std::string, Entry> g_envs;
unsigned g_gen = 0;
std::function<void()> g_notify;

bool there(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

// The environment as `env -0` gives it, written in hex (what reads a
// program's output keeps text, not NULs nor escapes): back to its entries.
std::vector<std::string> unhex(std::string_view hex) {
    std::vector<std::string> out;
    std::string cur;
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        const int a = nib(hex[i]), b = nib(hex[i + 1]);
        if (a < 0 || b < 0) break;
        const char c = static_cast<char>(a * 16 + b);
        if (c == '\0') {
            if (cur.find('=') != std::string::npos) out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (cur.find('=') != std::string::npos) out.push_back(std::move(cur));
    return out;
}

// What the project's folder sets beyond what the login shell had before it
// went there (its .blit/env, direnv's, mise's: the account's own startup
// files are blit's already), the shell's bookkeeping left out. A PATH the
// project puts folders before or after is that, around the PATH of what
// starts there (`base`: blit's own, or the agent's), not the login shell's
// in its place.
std::vector<std::string> beyond(const std::vector<std::string>& base, const std::vector<std::string>& login, const std::vector<std::string>& proj, std::vector<std::string>* path) {
    std::vector<std::string> out;
    auto value = [](const std::vector<std::string>& env, std::string_view name) {
        for (const std::string& e : env)
            if (e.size() > name.size() && e[name.size()] == '=' && std::string_view(e).starts_with(name)) return e.substr(name.size() + 1);
        return std::string();
    };
    for (const std::string& e : proj) {
        const std::string_view name = std::string_view(e).substr(0, e.find('='));
        if (name == "PWD" || name == "OLDPWD" || name == "SHLVL" || name == "_") continue;
        if (std::ranges::find(login, e) != login.end()) continue;
        if (name == "PATH") {
            const std::string was = value(login, "PATH"), now = e.substr(5), own = value(base, "PATH");
            if (const size_t at = was.empty() ? std::string::npos : now.find(was); at != std::string::npos && !own.empty()) {
                out.push_back("PATH=" + now.substr(0, at) + own + now.substr(at + was.size()));
                for (const std::string& part : {now.substr(0, at), now.substr(at + was.size())})
                    for (const std::string_view d : str_split(part, ':'))
                        if (!d.empty()) path->emplace_back(d);
                continue;
            }
        }
        out.push_back(e);
    }
    std::ranges::sort(out);
    return out;
}

// The shell line that asks: the environment it starts with, then the login
// shell's in the folder (the account's own shell where it takes sh's words,
// else sh), each as hex after its tag. `own_env`: the folder's .blit/env as
// it was checked to be trusted (trust.hpp), run as that text (not the file
// read again, which may have changed since); "" for none. `setup`: what a
// feature has run there (project_env_setup).
std::string asking(const std::string& folder, const std::string& own_env, const std::string& setup) {
    const std::string hex = "env -0 2>/dev/null | od -An -v -tx1 | tr -d ' \\n'";
    const std::string inner =
        "printf '\\nblit-env-login:'; " + hex + "; printf '\\n'; "
        "cd \"$1\" || exit 1; "
        + std::string(own_env.empty() ? "" : "blit_env=$2; set --; eval \"$blit_env\"; unset blit_env; ") + setup +
        "if command -v direnv >/dev/null 2>&1; then eval \"$(direnv export bash 2>/dev/null)\"; fi; "
        "if command -v mise >/dev/null 2>&1; then eval \"$(mise env -s bash 2>/dev/null)\"; fi; "
        "printf '\\nblit-env:'; " + hex + "; printf '\\n'";
    return "printf 'blit-env-base:'; " + hex + "; printf '\\n'; "
           "s=\"${SHELL:-/bin/sh}\"; case \"${s##*/}\" in bash|zsh|sh|dash|ksh|mksh|yash) ;; *) s=/bin/sh ;; esac; "
           "exec \"$s\" -lc " + sh_word(inner) + " sh " + sh_word(folder) + (own_env.empty() ? "" : " " + sh_word(own_env));
}

// How long after its failure number `failed` an environment may be asked for
// again: half a minute, then twice as long each time, half an hour at most.
std::chrono::milliseconds retry_after(unsigned failed) {
    u64 first = 30'000;
    if (const char* e = std::getenv("BLIT_ENV_RETRY_MS"); e && *e) first = std::strtoull(e, nullptr, 10);  // (the tests')
    return std::chrono::milliseconds(std::min<u64>(first << std::min(failed - 1, 10u), 1'800'000));
}

void ask(const std::string& root, unsigned gen, unsigned wait_ms, const std::string& setup, bool slow, unsigned failed = 0) {
    // (Told again once what waits for it may go on without it.)
    if (!failed) std::thread([wait_ms] {
        std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms + 50));
        std::function<void()> tell;
        {
            std::lock_guard l(g_mu);
            tell = g_notify;
        }
        if (tell) tell();
    }).detach();
    std::thread([root, gen, setup, slow, failed] {
        std::string host, folder = root;
        split_remote(root, &host, &folder);
        EngineSpec es;
        es.host = host;
        // (A folder's .blit/env waits until the folder is trusted, and asks
        // again once it has changed since: trust.hpp. Here or there.)
        std::string own;
        folder_scripts_ok(root, &own);
        es.argv = {"/bin/sh", "-c", asking(folder, own, setup)};
        es.timeout_ms = std::min((slow ? 60'000 : 20'000) << std::min(failed, 4u), 300'000);  // (longer each time: a cold Nix store may take minutes)
        std::string base, login, proj, said;
        std::vector<std::string> told;
        std::mutex m;
        EngineExit ex;
        auto e = Engine::run(
            std::move(es),
            [&](std::string_view line, Engine::Stream st) {
                std::lock_guard l(m);
                if (st == Engine::kErr) {
                    if (said.size() < 2000) said.append(line).push_back('\n');
                } else if (line.starts_with("blit-env-base:")) {
                    base = line.substr(14);
                } else if (line.starts_with("blit-env-login:")) {
                    login = line.substr(15);
                } else if (line.starts_with("blit-env-said:")) {
                    told.emplace_back(str_trim(line.substr(14)));
                } else if (line.starts_with("blit-env:")) {
                    proj = line.substr(9);
                }
            },
            [&](const EngineExit& x) {
                std::lock_guard l(m);
                ex = x;
            });
        while (!e->wait(200)) {}
        ProjectEnv got;
        got.ready = true;
        {
            std::lock_guard l(m);
            got.said = std::move(told);
            if (proj.empty()) {
                while (!said.empty() && said.back() == '\n') said.pop_back();
                got.error = !ex.started ? (ex.error.empty() ? std::string("its shell could not be started") : ex.error)
                            : ex.timed_out ? std::string("its shell took too long")
                                           : said.empty() ? std::string("its shell said nothing") : said.substr(said.rfind('\n') == std::string::npos ? 0 : said.rfind('\n') + 1);
            } else {
                got.vars = beyond(unhex(base), unhex(login), unhex(proj), &got.path);
                got.all = unhex(base);  // (what starts there, with the project's over it)
                for (const std::string& v : got.vars) {
                    const std::string_view name = std::string_view(v).substr(0, v.find('=') + 1);
                    std::erase_if(got.all, [&](const std::string& had) { return std::string_view(had).starts_with(name); });
                    got.all.push_back(v);
                }
            }
        }
        std::function<void()> tell;
        unsigned times = 0;
        {
            std::lock_guard l(g_mu);
            const auto it = g_envs.find(root);
            if (it == g_envs.end() || it->second.gen != gen) return;  // (forgotten meanwhile)
            Entry& now = it->second;
            times = now.failed = got.error.empty() ? 0 : now.failed + 1;
            now.asking = false;
            now.ended = std::chrono::steady_clock::now();
            now.env = std::move(got);
            tell = g_notify;
        }
        if (tell && times <= 1) tell();
        if (!times) return;
        // (And told once it may be asked again: what runs without it asks.)
        std::this_thread::sleep_for(retry_after(times) + std::chrono::milliseconds(20));
        {
            std::lock_guard l(g_mu);
            const auto it = g_envs.find(root);
            if (it == g_envs.end() || it->second.gen != gen || it->second.asking || it->second.failed != times) return;
            tell = g_notify;
        }
        if (tell) tell();
    }).detach();
}

// The files a project's environment comes from, as they are now: each one's
// time and size (.envrc, .blit/env, mise's, .env, Spack's), and direnv's folder of
// what is allowed (`direnv allow` after an edit changes it, the .envrc not).
// A folder here only: one there is asked again when told to.
std::string stamp(const std::string& root) {
    std::string out;
    auto add = [&](const std::string& path) {
        struct stat st;
        if (::stat(path.c_str(), &st) != 0) {
            out += "-;";
            return;
        }
#if defined(__APPLE__)
        const long long ns = static_cast<long long>(st.st_mtimespec.tv_sec) * 1'000'000'000ll + st.st_mtimespec.tv_nsec;
#else
        const long long ns = static_cast<long long>(st.st_mtim.tv_sec) * 1'000'000'000ll + st.st_mtim.tv_nsec;
#endif
        out += std::to_string(ns) + ":" + std::to_string(static_cast<long long>(st.st_size)) + ";";
    };
    for (const char* f : {"/.envrc", "/.blit/env", "/mise.toml", "/.mise.toml", "/.tool-versions", "/.env", "/spack.yaml", "/spack.lock", "/.spack-env/view"}) add(root + f);
    std::string data;
    if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x) data = x;
    else if (const char* home = std::getenv("HOME"); home && *home) data = std::string(home) + "/.local/share";
    if (!data.empty()) add(data + "/direnv/allow");
    return out;
}

// (Function-local: set by another file's static start.)
std::mutex& overlay_mu() {
    static std::mutex m;
    return m;
}
std::function<std::vector<std::string>(const std::string&)>& overlay_fn() {
    static std::function<std::vector<std::string>(const std::string&)> f;
    return f;
}
std::function<std::string(const std::string&, bool*)>& setup_fn() {
    static std::function<std::string(const std::string&, bool*)> f;
    return f;
}
constexpr unsigned kSlowMs = 30'000;  // (what a slow setup is waited for)

}  // namespace

std::string project_env_root(const std::string& dir) {
    std::string host, folder;
    if (split_remote(dir, &host, &folder)) return dir;
    std::string d = dir;
    while (d.size() > 1 && d.back() == '/') d.pop_back();
    for (std::string at = d; !at.empty();) {
        for (const char* mark : {"/.blit", "/.envrc", "/mise.toml", "/.mise.toml", "/.tool-versions", "/spack.yaml", "/.git", "/.jj"})
            if (there(at + mark)) return at;
        const size_t slash = at.rfind('/');
        if (slash == std::string::npos || slash == 0) break;
        at.resize(slash);
    }
    return d;
}

ProjectEnv project_env(const std::string& dir, unsigned wait_ms) {
    if (dir.empty()) return {.ready = true, .vars = {}, .all = {}, .path = {}, .said = {}, .error = {}};
    const std::string root = project_env_root(dir);
    std::string host, there;
    const std::string now = split_remote(root, &host, &there) ? std::string() : stamp(root);
    std::function<std::string(const std::string&, bool*)> setup_of;
    {
        std::lock_guard ol(overlay_mu());
        setup_of = setup_fn();
    }
    std::unique_lock l(g_mu);
    auto it = g_envs.find(root);
    // Its files changed since it was asked (an .envrc edited, or allowed):
    // asked again, what was had given meanwhile, for what cannot wait.
    ProjectEnv was;
    bool again = false;
    if (it != g_envs.end() && it->second.env.ready && it->second.stamp != now) {
        was = it->second.env;
        again = true;
        g_envs.erase(it);
        it = g_envs.end();
    }
    if (it == g_envs.end()) {
        Entry e;
        e.asked = std::chrono::steady_clock::now();
        e.gen = ++g_gen;
        e.stamp = now;
        if (again) e.env = was, e.env.ready = false;
        const std::string setup = setup_of ? setup_of(root, &e.slow) : std::string();
        it = g_envs.emplace(root, std::move(e)).first;
        ask(root, it->second.gen, it->second.slow ? std::max(wait_ms, kSlowMs) : wait_ms, setup, it->second.slow);
    }
    if (Entry& e = it->second; e.failed && !e.asking && std::chrono::steady_clock::now() - e.ended >= retry_after(e.failed)) {
        e.asking = true;
        const std::string setup = setup_of ? setup_of(root, &e.slow) : std::string();
        ask(root, e.gen, 0, setup, e.slow, e.failed);
    }
    if (it->second.slow && wait_ms) wait_ms = std::max(wait_ms, kSlowMs);
    ProjectEnv out = it->second.env;
    if (!out.ready && std::chrono::steady_clock::now() - it->second.asked > std::chrono::milliseconds(wait_ms)) {
        out.ready = true;
        out.error = "still being asked";
    }
    l.unlock();
    // (blit's own choices for the project over what its folder sets: they need no shell.)
    std::function<std::vector<std::string>(const std::string&)> over;
    {
        std::lock_guard ol(overlay_mu());
        over = overlay_fn();
    }
    if (over && out.ready)
        for (const std::string& v : over(root)) {
            const size_t eq = v.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            const bool before = v[eq - 1] == '^';  // ("PATH^=/a/bin": folders put first)
            const std::string name = v.substr(0, before ? eq - 1 : eq);
            std::string value = v.substr(eq + 1);
            if (before) {
                std::string prior;
                if (!project_env_get(out.vars, name, &prior) && !project_env_get(out.all, name, &prior) && name == "PATH") {
                    // (Not known yet: here, what starts here has blit's own; another machine's left alone.)
                    std::string h, p;
                    const char* own = std::getenv("PATH");
                    if (split_remote(root, &h, &p) || !own) continue;
                    prior = own;
                }
                for (const std::string_view d : str_split(value, ':'))
                    if (name == "PATH" && !d.empty()) out.path.emplace_back(d);
                value += prior.empty() ? std::string() : ":" + prior;
            }
            for (std::vector<std::string>* list : {&out.vars, &out.all}) {
                std::erase_if(*list, [&](const std::string& had) { return had.size() > name.size() && had[name.size()] == '=' && had.starts_with(name); });
                list->push_back(name + "=" + value);
            }
        }
    return out;
}

void project_env_overlay(std::function<std::vector<std::string>(const std::string& root)> fn) {
    std::lock_guard ol(overlay_mu());
    overlay_fn() = std::move(fn);
}

void project_env_setup(std::function<std::string(const std::string& root, bool* slow)> fn) {
    std::lock_guard ol(overlay_mu());
    setup_fn() = std::move(fn);
}

void project_env_forget(const std::string& dir) {
    std::lock_guard l(g_mu);
    g_envs.erase(project_env_root(dir));
}

void project_env_notify(std::function<void()> fn) {
    std::lock_guard l(g_mu);
    g_notify = std::move(fn);
}

bool project_env_get(const std::vector<std::string>& vars, std::string_view name, std::string* value) {
    for (const std::string& e : vars)
        if (e.size() > name.size() && e[name.size()] == '=' && std::string_view(e).starts_with(name)) {
            if (value) *value = e.substr(name.size() + 1);
            return true;
        }
    return false;
}

std::string project_env_expand(std::string_view text, const std::vector<std::string>& vars, bool own) {
    std::string out;
    auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '$' || i + 1 >= text.size()) {
            out += text[i];
            continue;
        }
        if (text[i + 1] == '$') {
            out += '$';
            ++i;
            continue;
        }
        size_t a = i + 1, b;
        const bool braced = text[a] == '{';
        if (braced) {
            b = text.find('}', a);
            if (b == std::string_view::npos) {
                out += text[i];
                continue;
            }
            ++a;
        } else {
            b = a;
            if (b < text.size() && std::isdigit(static_cast<unsigned char>(text[b]))) {
                out += text[i];
                continue;
            }
            while (b < text.size() && word(text[b])) ++b;
        }
        const std::string name(text.substr(a, b - a));
        std::string value;
        const char* mine = own && !name.empty() ? std::getenv(name.c_str()) : nullptr;
        if (!name.empty() && (project_env_get(vars, name, &value) || (mine && (value = mine, true)))) {
            out += value;
            i = braced ? b : b - 1;
        } else {
            out += text[i];  // (left as written)
        }
    }
    return out;
}

std::string project_env_exports(const std::vector<std::string>& vars) {
    std::string out;
    for (const std::string& e : vars) {
        const size_t eq = e.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        out += "export " + e.substr(0, eq) + "=" + sh_word(e.substr(eq + 1)) + "; ";
    }
    return out;
}

std::vector<std::string> dotenv_parse(std::string_view text, const std::vector<std::string>& outer) {
    std::vector<std::string> out;
    auto lookup = [&] {  // (those read so far over the outer ones)
        std::vector<std::string> all = outer;
        all.insert(all.end(), out.begin(), out.end());
        std::ranges::reverse(all);  // (the last given first: project_env_get takes the first)
        return all;
    };
    size_t i = 0;
    while (i < text.size()) {
        size_t eol = text.find('\n', i);
        if (eol == std::string_view::npos) eol = text.size();
        std::string_view line = text.substr(i, eol - i);
        const size_t next = eol + 1;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.starts_with("export ") || line.starts_with("export\t")) {
            line.remove_prefix(7);
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        }
        const size_t eq = line.find('=');
        auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; };
        std::string_view name = eq == std::string_view::npos ? std::string_view() : line.substr(0, eq);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.remove_suffix(1);
        if (line.empty() || line.front() == '#' || name.empty() || std::isdigit(static_cast<unsigned char>(name.front())) || !std::ranges::all_of(name, word)) {
            i = next;
            continue;
        }
        // The value: from after the = (in the whole text, as a "..." one goes on over lines).
        size_t at = static_cast<size_t>(line.data() - text.data()) + eq + 1;
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) ++at;
        std::string value;
        if (at < text.size() && text[at] == '\'') {
            const size_t close = text.find('\'', at + 1);
            const size_t end = close == std::string_view::npos ? eol : close;
            value = std::string(text.substr(at + 1, end - at - 1));
            const size_t after = close == std::string_view::npos ? eol : text.find('\n', close);
            i = after == std::string_view::npos ? text.size() : after + 1;
        } else if (at < text.size() && text[at] == '"') {
            size_t k = at + 1;
            std::string raw;
            for (; k < text.size() && text[k] != '"'; ++k) {
                if (text[k] == '\\' && k + 1 < text.size()) {
                    const char e = text[++k];
                    raw += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == '$' ? '\x01' : e;  // (\$ a $ that is not expanded)
                } else {
                    raw += text[k];
                }
            }
            value = project_env_expand(raw, lookup(), true);
            std::ranges::replace(value, '\x01', '$');
            const size_t after = k < text.size() ? text.find('\n', k) : std::string_view::npos;
            i = after == std::string_view::npos ? text.size() : after + 1;
        } else {
            std::string_view v = text.substr(at, eol - at);
            if (const size_t hash = v.find(" #"); hash != std::string_view::npos) v = v.substr(0, hash);
            if (const size_t hash = v.find("\t#"); hash != std::string_view::npos) v = v.substr(0, hash);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.remove_suffix(1);
            value = project_env_expand(v, lookup(), true);
            i = next;
        }
        const std::string key(name);
        std::erase_if(out, [&](const std::string& e) { return e.size() > key.size() && e[key.size()] == '=' && e.starts_with(key); });
        out.push_back(key + "=" + value);
    }
    return out;
}

std::string project_env_dump(const std::string& dir) {
    for (int waited = 0; waited < 20'000; waited += 50) {
        const ProjectEnv e = project_env(dir, 60'000);
        if (e.ready) {
            if (!e.error.empty()) return "error: " + e.error;
            std::string out;
            for (const std::string& v : e.vars) out += (out.empty() ? "" : " | ") + v;
            return out.empty() ? "none" : out;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return "not come";
}

}  // namespace blit
