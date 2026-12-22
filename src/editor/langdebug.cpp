#include "langdebug.hpp"

#include <algorithm>

#include "json.hpp"
#include "jsproject.hpp"
#include "shell.hpp"

namespace blit {

namespace {

// Node's debugger is Microsoft's js-debug, VS Code's own: a server on a TCP
// port that gives one program two sessions, a parent that starts it and a
// child, asked for by "startDebugging", that debugs it. This script, run by
// the Node that is there, makes one debug adapter of it on its input and
// output: `serve SERVER` starts the server and joins the first child to its
// parent; each other child (a worker, a process the program starts, as
// Vitest's test files are) is passed on as "blitChild", and `connect PORT`
// is that one's adapter.
constexpr std::string_view kJsRelay = R"JS(const net = require('net'), cp = require('child_process');
const [mode, a] = process.argv.slice(1);
let server, port = 0, parent, child, joined = mode === 'connect', init, launch, launched, nextSeq = 1 << 30, ended = false;
const asked = new Map(), waiting = [], ready = new Set();
const fail = why => { process.stderr.write(why + '\n'); quit(1); };
const quit = code => { if (ended) return; ended = true; if (server) server.kill(); process.exitCode = code; setTimeout(() => process.exit(code), 50); };
const put = (to, m) => { const t = Buffer.from(JSON.stringify(m)); to.write(`Content-Length: ${t.length}\r\n\r\n`); to.write(t); };
// (Its threads count from 0, which is no thread to most: from 1 here.)
const bump = (o, k, by) => { if (o && typeof o[k] === 'number') o[k] += by; };
const say = m => { bump(m.body, 'threadId', 1); if (m.body && m.command === 'threads') for (const t of m.body.threads || []) bump(t, 'id', 1); put(process.stdout, m); };
const tell = (to, m) => { bump(m.arguments, 'threadId', -1); put(to, m); };
const reader = on => { let buf = Buffer.alloc(0); return d => {
  buf = Buffer.concat([buf, d]);
  for (;;) {
    const h = buf.indexOf('\r\n\r\n');
    if (h < 0) return;
    const n = +(/content-length: *(\d+)/i.exec(buf.toString('latin1', 0, h)) || [0, 0])[1];
    if (buf.length < h + 4 + n) return;
    const m = JSON.parse(buf.toString('utf8', h + 4, h + 4 + n));
    buf = buf.subarray(h + 4 + n);
    on(m);
  } }; };
const own = (to, command, args) => put(to, { seq: nextSeq++, type: 'request', command, arguments: args });
const dial = (on, up, gone) => { const s = net.connect(port, '127.0.0.1', () => up(s)); s.on('data', reader(m => on(s, m))); s.on('error', () => {}); s.on('close', gone); return s; };
function heard(from, m) {
  if (m.type === 'response') {
    if (m.request_seq >= 1 << 30) {
      if (from === child && launched && m.request_seq === launched) say({ ...m, request_seq: launch.seq, command: launch.command });
      else if (from === parent && !child && !m.success) say({ ...m, request_seq: launch.seq, command: launch.command });
      return;
    }
    if (from === parent && !joined && launch && m.request_seq === launch.seq && m.success) return;
    return say(m);
  }
  if (m.type === 'request') {
    if (m.command === 'startDebugging') {
      put(from, { seq: nextSeq++, type: 'response', request_seq: m.seq, command: m.command, success: true, body: {} });
      if (!joined) return join(m.arguments);
      return say({ seq: nextSeq++, type: 'event', event: 'blitChild', body: { ...m.arguments, port } });
    }
    const seq = nextSeq++;
    asked.set(seq, [from, m.seq]);
    return say({ ...m, seq });
  }
  if (m.event === 'loadedSource' || (m.event === 'output' && m.body.category === 'telemetry')) return;
  // (A program that failed: said only in words, as an adapter's `exited` elsewhere.)
  const code = m.event === 'output' && /^Process exited with code (\d+)/.exec(m.body.output || '');
  if (code) return say({ seq: nextSeq++, type: 'event', event: 'exited', body: { exitCode: +code[1] } });
  if (from === parent && !(mode === 'connect')) {
    if (m.event === 'initialized') return own(parent, 'configurationDone', {});
    if (m.event === 'terminated' || m.event === 'output' || m.event === 'exited') return say(m);
    return;
  }
  if (from === child && m.event === 'terminated') return;
  if (m.event === 'initialized') { if (ready.has(from)) return; ready.add(from); }  // (said twice)
  say(m);
}
function join(args) {
  joined = true;
  child = dial(heard, s => {
    own(s, 'initialize', init.arguments);
    launched = nextSeq;
    own(s, args.request, args.configuration);
    for (const m of waiting.splice(0)) tell(s, m);
  }, () => {});
}
process.stdin.on('data', reader(m => {
  if (m.type === 'response') { const w = asked.get(m.request_seq); asked.delete(m.request_seq); if (w) put(w[0], { ...m, request_seq: w[1] }); return; }
  if (mode === 'connect') return parent ? tell(parent, m) : waiting.push(m);
  if (m.command === 'initialize') init = m;
  if (m.command === 'launch' || m.command === 'attach') launch = m;
  if (!parent) return waiting.push(m);
  if (['initialize', 'launch', 'attach', 'disconnect', 'terminate'].includes(m.command)) return tell(parent, m);
  child && !child.connecting ? tell(child, m) : waiting.push(m);
}));
process.stdin.on('end', () => quit(0));
process.on('SIGTERM', () => quit(0));
const up = () => dial(heard, s => { parent = s; for (const m of waiting.splice(0)) tell(s, m); }, () => quit(0));
if (mode === 'connect') { port = +a; up(); }
else {
  server = cp.spawn(...(a.endsWith('.js') ? [process.execPath, [a, '0', '127.0.0.1']] : [a, ['0', '127.0.0.1']]), { stdio: ['ignore', 'pipe', 'inherit'] });
  server.on('error', e => fail(String(e.message)));
  server.on('exit', c => ended || fail('js-debug stopped (exit ' + c + ')'));
  server.stdout.on('data', d => { const m = /:(\d+)\s*$/m.exec(String(d)); if (m && !port) { port = +m[1]; up(); } });
}
)JS";

std::string js_relay(const std::string& mode, const std::string& what) { return "exec node -e " + sh_word(kJsRelay) + " " + mode + " " + what; }

// js-debug's server: blit's own copy (install.cpp's), Mason's (Neovim's),
// or a program of either name on the PATH.
std::string js_adapter() {
    return "command -v node >/dev/null 2>&1 || { echo 'blit-no-debugger: node' >&2; exit 127; }; s=; "
           "for f in \"$HOME/.local/share/blit/js-debug\" \"$HOME/.local/share/nvim/mason/packages/js-debug-adapter/js-debug\"; do "
           "[ -z \"$s\" ] && [ -f \"$f/src/dapDebugServer.js\" ] && s=$f/src/dapDebugServer.js; done; "
           "[ -n \"$s\" ] || s=$(command -v js-debug-adapter || command -v js-debug) || { echo 'blit-no-debugger: js-debug' >&2; exit 127; }; " +
           js_relay("serve", "\"$s\"");
}

std::string js_child(i64 port) { return js_relay("connect", std::to_string(port)); }

std::string js_launch(const ScriptLaunch& l) {
    const std::string dir = json::quoted(l.dir);
    std::string a = "{\"type\":\"pwa-node\",\"request\":\"launch\",\"name\":" + json::quoted(l.program.substr(l.program.rfind('/') + 1)) + ",\"program\":" + json::quoted(l.program) +
                    ",\"args\":" + l.args + ",\"cwd\":" + dir + ",\"console\":" + (l.terminal ? "\"integratedTerminal\"" : "\"internalConsole\"");
    // (outputCapture: what the program writes to its output itself, not
    // console.log's alone. Node's own files are stepped over. The folder is
    // where a compiled file's source maps are looked for.)
    a += ",\"outputCapture\":\"std\",\"skipFiles\":[\"<node_internals>/**\"],\"__workspaceFolder\":" + dir;
    if (!l.runtime.empty()) a += ",\"runtimeExecutable\":" + json::quoted(l.runtime);
    return a + "}";
}

// (js-debug's "3" is the third hit alone; blit's is from the third on.)
std::string js_hits(std::string_view typed) {
    const bool number = !typed.empty() && std::ranges::all_of(typed, [](char c) { return c >= '0' && c <= '9'; });
    return (number ? ">= " : "") + std::string(typed);
}

std::string js_folder(const std::string& program) { return js_package_dir(program.substr(0, program.rfind('/'))); }

// tsx, where the project has it: it runs what Node's own reading of
// TypeScript does not (enums, paths, JSX).
std::string js_runtime(const std::string& program) {
    if (!js_file(program) || program.ends_with("js")) return {};
    return js_program(program.substr(0, program.rfind('/')), "tsx");
}

}  // namespace

const std::vector<ScriptDebugger>& script_debuggers() {
    static const std::vector<ScriptDebugger> list = {
        {"js-debug", "node", "//", js_file, {"process.stdin", "readline"}, js_adapter, js_child, js_launch, js_hits, js_folder, js_runtime},
    };
    return list;
}

const ScriptDebugger* script_debugger_named(std::string_view name) {
    for (const ScriptDebugger& d : script_debuggers())
        if (name == d.name) return &d;
    return nullptr;
}

const ScriptDebugger* script_debugger_for(std::string_view path) {
    for (const ScriptDebugger& d : script_debuggers())
        if (d.own(path)) return &d;
    return nullptr;
}

}  // namespace blit
