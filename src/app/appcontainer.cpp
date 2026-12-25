// Dev containers: the working folder opened inside the container its
// devcontainer.json describes (.devcontainer/devcontainer.json, or
// .devcontainer.json), as a folder on another machine is over ssh: the
// container is made (its image, or one built from its Dockerfile) and
// started with docker, with the folder mounted at its workspaceFolder;
// postCreateCommand is run in it once, when it is made; and then
// "docker://NAME/workspace" is opened, blit's agent copied in and run
// through docker exec (remote.cpp). Made once, the same container is
// started again the next time; "Rebuild the dev container" makes it anew.
//
// Of devcontainer.json: image; build.dockerfile and build.context (or
// dockerFile and context); workspaceFolder; workspaceMount; mounts;
// runArgs, privileged, init, capAdd, securityOpt; containerEnv and
// containerUser; remoteEnv and remoteUser (blit's agent and what it starts);
// forwardPorts; overrideCommand; initializeCommand (on the folder's
// machine), onCreateCommand, updateContentCommand, postCreateCommand (once,
// when it is made), postStartCommand (each time it is started) and
// postAttachCommand (each time it is opened), each a string, a program and
// its arguments, or an object of either. The other keys (features,
// customizations, a docker-compose file...) are named when it is opened, as
// what blit takes no notice of. A folder on another machine (ssh://) has its
// container made there, by docker there, run by blit's agent there; its
// workspace is docker://NAME@HOST/... Where docker is not, Podman does all
// of this (podman://NAME/workspace). BLIT_DOCKER and BLIT_PODMAN name others
// (the tests' stand-ins).
#include <cctype>
#include <cstdlib>
#include <format>
#include <memory>

#include "appcontainer.hpp"
#include "containers.hpp"
#include "gitpanel.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// JSON with comments and trailing commas (as devcontainer.json may have) as JSON.
std::string plain_json(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') {  // a string, as it is
            const size_t start = i++;
            while (i < s.size() && s[i] != '"') i += s[i] == '\\' ? 2 : 1;
            out.append(s.substr(start, std::min(i, s.size() - 1) - start + 1));
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
            out += '\n';
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const size_t end = s.find("*/", i + 2);
            i = end == std::string_view::npos ? s.size() : end + 1;
        } else if (c == ',') {
            size_t j = i + 1;  // (a comma before a closing bracket is left out, comments between them or not)
            for (;;) {
                while (j < s.size() && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r')) ++j;
                if (s.substr(j, 2) == "//") j = std::min(s.find('\n', j), s.size());
                else if (s.substr(j, 2) == "/*") j = std::min(s.find("*/", j + 2), s.size() - 2) + 2;
                else break;
            }
            if (j < s.size() && (s[j] == '}' || s[j] == ']')) continue;
            out += c;
        } else {
            out += c;
        }
    }
    return out;
}

std::string folder_of(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? std::string(".") : s == 0 ? std::string("/") : p.substr(0, s);
}

// A container's name for a folder: its name and a hash of its path.
std::string container_name(const std::string& root) {
    u64 h = 1469598103934665603ull;
    for (const char c : root) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    std::string name;
    for (const char c : base_name(root)) name += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '-';
    if (name.empty()) name = "folder";
    return std::format("blit-{}-{:08x}", name, static_cast<u32>(h ^ (h >> 32)));
}

// A --mount's fields, as docker reads them: CSV, where a field in double
// quotes may hold commas, and "" in it is a quote.
std::vector<std::string> mount_fields(std::string_view s) {
    std::vector<std::string> out(1);
    bool quoted = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quoted) {
            if (c != '"') out.back() += c;
            else if (i + 1 < s.size() && s[i + 1] == '"') out.back() += '"', ++i;
            else quoted = false;
        } else if (c == ',') {
            out.emplace_back();
        } else if (c == '"') {
            quoted = true;
        } else {
            out.back() += c;
        }
    }
    return out;
}

// The fields as a --mount (each with a comma or a quote in it in quotes).
std::string mount_of(const std::vector<std::string>& fields) {
    std::string out;
    for (const std::string& f : fields) {
        if (!out.empty()) out += ',';
        if (f.find_first_of(",\"\r\n") == std::string::npos) {
            out += f;
            continue;
        }
        out += '"';
        for (const char c : f) out += c == '"' ? std::string("\"\"") : std::string(1, c);
        out += '"';
    }
    return out;
}

std::string first_line(const std::string& err, const std::string& out) {
    const std::string& s = err.empty() ? out : err;
    std::string line = s.substr(0, s.find('\n'));
    return line.empty() ? std::string("it failed") : line;
}

// Whether inspect failed for there being no such container ("Error: No such
// object: x"; Podman's: "Error: no such object: "x"").
bool no_such(const std::string& err) { return err.find("o such object") != std::string::npos || err.find("o such container") != std::string::npos; }

}  // namespace

// One of devcontainer.json's commands: a string (for a shell), a program
// and its arguments, or an object of either (each run, one after another).
static ContainerPlan::Commands commands_of(const json::Value& v) {
    ContainerPlan::Commands out;
    auto one = [&](const json::Value& c) {
        if (c.is_string() && !c.str().empty()) {
            out.push_back({"/bin/sh", "-c", std::string(c.str())});
        } else if (c.is_array()) {
            std::vector<std::string> argv;
            for (const json::Value a : c)
                if (a.is_string()) argv.emplace_back(a.str());
            if (!argv.empty()) out.push_back(std::move(argv));
        }
    };
    if (v.is_object())
        for (const json::Value c : v) one(c);
    else
        one(v);
    return out;
}

// What it needs to be made, from devcontainer.json (false: there is none,
// or it says nothing that can be used; err says why). The folder may be on
// another machine (ssh://): the paths docker is given are that machine's.
bool ContainerFeature::make_plan(const std::string& root, ContainerPlan* plan, std::string* err) {
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    std::string file, text, why;
    for (const char* at : {"/.devcontainer/devcontainer.json", "/.devcontainer.json"}) {
        if (remote ? fs_read_whole(root + at, &text, &why, 1u << 20, {}) : (kind_of(root + at) && std::string_view(kind_of(root + at)) == "file")) {
            file = (remote ? there : root) + at;
            break;
        }
    }
    if (file.empty()) return *err = "No devcontainer.json in " + root, false;
    if (!remote && !fs_read_whole(file, &text, &why, 1u << 20, {})) return *err = why, false;
    json::Doc doc;
    if (!doc.parse(plain_json(text)) || !doc.root().is_object()) return *err = (remote ? root.substr(0, root.size() - there.size()) : std::string()) + file + " is not JSON", false;
    const json::Value c = doc.root();
    const std::string base = remote ? there : root;  // (the folder as docker, on its machine, names it)
    const std::string here = folder_of(file);
    auto resolve = [&](std::string_view p) { return p.starts_with('/') ? std::string(p) : here + "/" + std::string(p); };
    ContainerPlan& p = *plan;
    p = {};
    p.root = root;
    p.host = remote ? host : std::string();
    p.there = base;
    p.name = container_name(root);
    p.image = std::string(c["image"].str());
    const json::Value build = c["build"];
    std::string dockerfile(build["dockerfile"].str());
    if (dockerfile.empty()) dockerfile = std::string(c["dockerFile"].str());
    if (!dockerfile.empty()) {
        p.dockerfile = resolve(dockerfile);
        std::string context(build["context"].str());
        if (context.empty()) context = std::string(c["context"].str());
        p.context = context.empty() ? folder_of(p.dockerfile) : resolve(context);
        p.image = p.name + "-image";
    }
    if (p.image.empty()) return *err = (remote ? root.substr(0, root.size() - there.size()) : std::string()) + file + " names no image and no Dockerfile", false;
    p.workspace = std::string(c["workspaceFolder"].str());
    if (p.workspace.empty()) p.workspace = "/workspaces/" + base_name(base);
    auto fill = [&](std::string f) {
        for (const auto& [from, to] : {std::pair{"${localWorkspaceFolder}", base}, std::pair{"${containerWorkspaceFolder}", p.workspace},
                                       std::pair{"${localWorkspaceFolderBasename}", base_name(base)}, std::pair{"${devcontainerId}", p.name}})
            for (size_t at = 0; (at = f.find(from, at)) != std::string::npos; at += to.size()) f.replace(at, std::string_view(from).size(), to);
        return f;
    };
    // (The paths put in field by field, then quoted as they need: a comma in
    // one would end its field.)
    const std::string_view mount = c["workspaceMount"].str();
    std::vector<std::string> fields = mount.empty() ? std::vector<std::string>{"type=bind", "source=" + base, "target=" + p.workspace} : mount_fields(mount);
    for (std::string& f : fields) f = fill(f);
    p.mount = mount_of(fields);
    for (const json::Value m : c["mounts"]) {  // ("source=...,target=...,type=..." or {source, target, type})
        if (m.is_string()) {
            std::vector<std::string> f = mount_fields(m.str());
            for (std::string& x : f) x = fill(x);
            p.mounts.push_back(mount_of(f));
        } else if (m.is_object()) {
            std::vector<std::string> f;
            for (const json::Value x : m) f.push_back(std::string(x.key()) + "=" + fill(std::string(x.is_string() ? x.str() : x.boolean() ? "true" : "false")));
            p.mounts.push_back(mount_of(f));
        }
    }
    for (const json::Value a : c["runArgs"])
        if (a.is_string()) p.run_args.emplace_back(a.str());
    if (c["privileged"].boolean()) p.run_args.emplace_back("--privileged");
    if (c["init"].boolean()) p.run_args.emplace_back("--init");
    for (const json::Value a : c["capAdd"])
        if (a.is_string()) p.run_args.push_back("--cap-add=" + std::string(a.str()));
    for (const json::Value a : c["securityOpt"])
        if (a.is_string()) p.run_args.push_back("--security-opt=" + std::string(a.str()));
    for (const json::Value e : c["containerEnv"])
        if (e.is_string()) p.env.push_back(std::string(e.key()) + "=" + std::string(e.str()));
    for (const json::Value e : c["remoteEnv"])
        if (e.is_string()) p.remote_env.push_back(std::string(e.key()) + "=" + std::string(e.str()));
    p.user = std::string(c["containerUser"].str());
    p.remote_user = std::string(c["remoteUser"].str());
    for (const json::Value f : c["forwardPorts"])
        if (f.is_number()) p.ports.push_back(std::to_string(f.integer()));
        else if (f.is_string() && !f.str().empty()) p.ports.emplace_back(f.str());
    if (const json::Value o = c["overrideCommand"]; o.exists() && !o.boolean(true)) p.override_command = false;
    p.initialize = commands_of(c["initializeCommand"]);
    p.on_create = commands_of(c["onCreateCommand"]);
    p.update_content = commands_of(c["updateContentCommand"]);
    p.post_create = commands_of(c["postCreateCommand"]);
    p.post_start = commands_of(c["postStartCommand"]);
    p.post_attach = commands_of(c["postAttachCommand"]);
    static constexpr std::string_view kUsed[] = {
        "image", "build", "dockerFile", "context", "workspaceFolder", "workspaceMount", "mounts", "runArgs", "privileged", "init", "capAdd", "securityOpt",
        "containerEnv", "remoteEnv", "containerUser", "remoteUser", "forwardPorts", "overrideCommand", "initializeCommand", "onCreateCommand",
        "updateContentCommand", "postCreateCommand", "postStartCommand", "postAttachCommand", "name", "$schema",
    };
    for (const json::Value k : c)
        if (std::ranges::find(kUsed, k.key()) == std::end(kUsed)) p.ignored.emplace_back(k.key());
    return true;
}

// "Open in the dev container": the container started (made first if it
// is not there), then its workspace opened. The folder may be on another
// machine: docker there, run by blit's agent there, and the container
// reached through it (docker://NAME@HOST).
void ContainerFeature::open(bool anew) {
    const std::string* root = workspace_.open_folder();
    const std::string folder = root ? *root : workspace_.default_workdir();
    if (folder.starts_with("docker://") || folder.starts_with("podman://")) return status_.notify("The folder is in a container already");
    auto plan = std::make_shared<ContainerPlan>();
    std::string why;
    if (!make_plan(folder, plan.get(), &why)) return status_.notify(why, 2);
    if (!plan->ignored.empty()) {
        std::string keys;
        for (size_t i = 0; i < plan->ignored.size(); ++i) keys += (i == 0 ? "" : i + 1 == plan->ignored.size() ? " and " : ", ") + plan->ignored[i];
        status_.notify("devcontainer.json: blit takes no notice of " + keys, 0);
    }
    // docker (or podman) with these words: here, or on the folder's machine (by its agent).
    auto docker = [plan](std::vector<std::string> words) { return engine_argv(plan->engine, std::move(words)); };
    auto run = [this, plan](std::vector<std::string> argv, std::function<void(int, const std::string&, const std::string&)> done) {
        tasks_.host_run(plan->host, std::move(argv), plan->host.empty() ? plan->root : plan->there, std::move(done));
    };
    // The first thing asked of docker: where there is none, podman is asked
    // that, and all that follows.
    auto first = [this, plan, docker, run](const std::vector<std::string>& words, std::function<void(int, const std::string&, const std::string&)> done) {
        run(docker(words), [this, plan, docker, run, words, done](int code, const std::string& out, const std::string& err) {
            if (!engine_missing(code, err)) return done(code, out, err);
            plan->engine = "podman";
            run(docker(words), [this, plan, done](int code2, const std::string& out2, const std::string& err2) {
                if (engine_missing(code2, err2)) return status_.notify(engine_failed(code2, err2, plan->host, "docker"), 2);
                done(code2, out2, err2);
            });
        });
    };
    // Commands run one after another in the container (in its workspace, as
    // its remoteUser), then `then`; one that fails is said, and the rest go on.
    using Steps = std::shared_ptr<std::vector<std::pair<std::string, std::vector<std::string>>>>;
    auto in_turn = std::make_shared<std::function<void(Steps, size_t, std::function<void()>)>>();
    *in_turn = [this, run, in_turn](Steps steps, size_t i, std::function<void()> then) {
        if (i >= steps->size()) return then();
        const auto& [what, argv] = (*steps)[i];
        status_.notify("Running its " + what + "\xE2\x80\xA6");
        run(argv, [this, what, steps, i, then, in_turn](int code, const std::string& out, const std::string& err) {
            if (code != 0) status_.notify("Its " + what + " failed: " + first_line(err, out), 1);
            (*in_turn)(steps, i + 1, then);
        });
    };
    auto inside = [plan, docker](const ContainerPlan::Commands& cs, const char* what, Steps steps) {
        for (const std::vector<std::string>& c : cs) {
            std::vector<std::string> argv = {"exec", "-w", plan->workspace};
            if (!plan->remote_user.empty()) argv.insert(argv.end(), {"-u", plan->remote_user});
            argv.push_back(plan->name);
            argv.insert(argv.end(), c.begin(), c.end());
            steps->emplace_back(what, docker(std::move(argv)));
        }
    };
    auto opened = [this, plan, in_turn, inside] {
        auto then = [this, plan] {
            const std::string at = plan->name + (plan->host.empty() ? "" : "@" + plan->host), host = plan->engine + ":" + at;
            RemoteHost h;
            h.env = plan->remote_env;
            h.user = plan->remote_user;
            Remote::set_own_host(host, std::move(h));
            status_.notify("In the dev container " + plan->name);
            session_.open_project(plan->engine + "://" + at + plan->workspace);
            for (const std::string& port : plan->ports) session_.forward_port(host, port);
        };
        Steps steps = std::make_shared<Steps::element_type>();
        inside(plan->post_attach, "postAttachCommand", steps);
        (*in_turn)(steps, 0, then);
    };
    auto started = [plan, in_turn, inside, opened] {  // (each time it is started: postStartCommand)
        Steps steps = std::make_shared<Steps::element_type>();
        inside(plan->post_start, "postStartCommand", steps);
        (*in_turn)(steps, 0, opened);
    };
    auto make = [this, plan, docker, run, in_turn, inside, started] {
        auto start = [this, plan, docker, run, in_turn, inside, started] {
            std::vector<std::string> argv = {"run", "-d", "--name", plan->name, "--label", "blit.folder=" + plan->root, "--mount", plan->mount, "-w", plan->workspace};
            for (const std::string& e : plan->env) argv.insert(argv.end(), {"-e", e});
            for (const std::string& m : plan->mounts) argv.insert(argv.end(), {"--mount", m});
            if (!plan->user.empty()) argv.insert(argv.end(), {"-u", plan->user});
            // (Podman, where SELinux is on: the folder is not the container's to read without this.)
            if (plan->engine == "podman") argv.insert(argv.end(), {"--security-opt", "label=disable"});
            argv.insert(argv.end(), plan->run_args.begin(), plan->run_args.end());
            argv.push_back(plan->image);
            if (plan->override_command) argv.insert(argv.end(), {"/bin/sh", "-c", "trap 'exit 0' TERM; while sleep 1000; do :; done"});
            status_.notify("Starting the dev container\xE2\x80\xA6");
            run(docker(std::move(argv)), [this, plan, in_turn, inside, started](int code, const std::string& out, const std::string& err) {
                if (code != 0) return status_.notify("The dev container did not start: " + first_line(err, out), 2);
                // Made: onCreateCommand, updateContentCommand and postCreateCommand, once.
                Steps steps = std::make_shared<Steps::element_type>();
                inside(plan->on_create, "onCreateCommand", steps);
                inside(plan->update_content, "updateContentCommand", steps);
                inside(plan->post_create, "postCreateCommand", steps);
                (*in_turn)(steps, 0, started);
            });
        };
        if (plan->dockerfile.empty()) return start();
        status_.notify("Building the dev container's image\xE2\x80\xA6");
        run(docker({"build", "-t", plan->image, "-f", plan->dockerfile, plan->context}), [this, start](int code, const std::string& out, const std::string& err) {
            if (code != 0) return status_.notify("The dev container's image did not build: " + first_line(err, out), 2);
            start();
        });
    };
    // docker asked whether it is running, when what was asked of it failed
    // for another reason than that the container is not there: if it is
    // not, that is said (and not that an image did not build).
    auto unless_down = [this, plan, docker, run](std::function<void()> then) {
        run(docker(plan->engine == "docker" ? std::vector<std::string>{"info", "--format", "{{.ServerVersion}}"} : std::vector<std::string>{"info"}), [this, plan, then](int code, const std::string&, const std::string& err) {
            if (code == 0) return then();
            if (code < 0) return status_.notify(err, 2);  // (it could not be asked)
            const std::string down = plan->engine + (plan->engine == "docker" ? " is not running" : " does not work");
            status_.notify(down, 2, down + ": " + err);
        });
    };
    auto go = [this, plan, anew, docker, first, run, make, started, opened, unless_down] {
        if (anew) {  // (made anew: the one there goes first)
            first({"rm", "-f", plan->name}, [make, unless_down](int code, const std::string&, const std::string&) {
                if (code != 0) return unless_down(make);
                make();
            });
            return;
        }
        // Already made: started, if it is not running.
        first({"inspect", "-f", "{{.State.Running}}", plan->name}, [this, plan, docker, run, make, started, opened, unless_down](int code, const std::string& out, const std::string& err) {
            if (code < 0) return status_.notify(err, 2);  // (it could not be asked)
            if (code != 0 && !no_such(err)) return unless_down(make);  // (docker may not be running)
            if (code != 0) return make();
            if (out.starts_with("true")) return opened();
            run(docker({"start", plan->name}), [this, started](int code2, const std::string& out2, const std::string& err2) {
                if (code2 != 0) return status_.notify("The dev container did not start: " + first_line(err2, out2), 2);
                started();
            });
        });
    };
    // initializeCommand first, on the folder's machine (not in the container).
    if (plan->initialize.empty()) return go();
    Steps steps = std::make_shared<Steps::element_type>();
    for (const std::vector<std::string>& c : plan->initialize) steps->emplace_back("initializeCommand", c);
    (*in_turn)(steps, 0, go);
}

}  // namespace blit
