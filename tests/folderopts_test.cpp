// A folder's own language server settings read from its .blit/init.lua
// (folderopts.hpp): what blit.opt is set to under lsp., flattened as
// blit's own scripts are; everything else dropped or stubbed; a script
// that runs forever or does not parse stopped with what it set before.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "folderopts.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The settings read, "key=value@from" joined by " | ", and the error after " ! ".
static std::string read(const std::string& text) {
    std::string err;
    std::vector<std::string> got;
    for (const ConfigSetting& s : folder_lsp_settings(text, "/p/.blit/init.lua", &err)) got.push_back(s.key + "=" + s.value + "@" + s.from);
    std::ranges::sort(got);  // (a table's fields come in no order)
    std::string out;
    for (const std::string& g : got) out += (out.empty() ? "" : " | ") + g;
    if (!err.empty()) out += " ! " + err;
    return out;
}

int main() {
    check("one setting, with its line", read("blit.opt.lsp.enabled = false\n"), "lsp.enabled=false@/p/.blit/init.lua:1");
    check("a table of fields flattened, a list kept a list",
          read("\nblit.opt.lsp.servers.fw = {cmd = 'fake', args = {'--name', 'fw'}, enabled = true}\n"),
          "lsp.servers.fw.args=[\"--name\", \"fw\"]@/p/.blit/init.lua:2 | lsp.servers.fw.cmd=\"fake\"@/p/.blit/init.lua:2 | lsp.servers.fw.enabled=true@/p/.blit/init.lua:2");
    check("a server turned off by a table", read("blit.opt.lsp.servers.fakec = {enabled = false}"), "lsp.servers.fakec.enabled=false@/p/.blit/init.lua:1");
    check("nested sections by path", read("blit.opt.lsp.servers.x.enabled = false"), "lsp.servers.x.enabled=false@/p/.blit/init.lua:1");
    check("a whole lsp table", read("blit.opt.lsp = {inlay_hints = false, servers = {y = {cmd = 'y'}}}"),
          read("blit.opt.lsp = {servers = {y = {cmd = 'y'}}, inlay_hints = false}"));
    check("settings that are not lsp's dropped", read("blit.opt.font.size = 20\nblit.opt.editor = {modal = false}\nblit.opt.lsp.timeout_ms = 900\n"),
          "lsp.timeout_ms=900@/p/.blit/init.lua:3");
    check("a setting read back as this script set it", read("blit.opt.lsp.servers.a = {cmd = 'a'}\nif blit.opt.lsp.servers.a.cmd == 'a' then blit.opt.lsp.servers.b = {cmd = 'b'} end\n"),
          "lsp.servers.a.cmd=\"a\"@/p/.blit/init.lua:1 | lsp.servers.b.cmd=\"b\"@/p/.blit/init.lua:2");
    check("a setting not set reads nil", read("if blit.opt.lsp.enabled == nil then blit.opt.lsp.enabled = true end"), "lsp.enabled=true@/p/.blit/init.lua:1");
    check("a section that is none: nil, as blit's own scripts have it", read("blit.opt.lsp.enabled = (blit.opt.nothing == nil and blit.opt.lsp.server == nil and blit.opt.lsp.servers ~= nil)"),
          "lsp.enabled=true@/p/.blit/init.lua:1");
    check("the rest of blit is a stub that does nothing",
          read("blit.keys['Show Build'] = '<C-y>'\nblit.command('Mine', function() end)\nblit.on('save', print)\nlocal x = blit.ui.panel.thing\nblit.build.add('X', {})\nblit.opt.lsp.enabled = false\n"),
          "lsp.enabled=false@/p/.blit/init.lua:6");
    check("no files, no programs, no modules",
          read("blit.opt.lsp.enabled = (io == nil and os == nil and require == nil and dofile == nil and loadfile == nil and load == nil and debug == nil and package == nil)"),
          "lsp.enabled=true@/p/.blit/init.lua:1");
    check("string, table and math are there", read("blit.opt.lsp.servers.s = {cmd = string.upper('x') .. table.concat({'a', 'b'}) .. math.floor(2.5)}"),
          "lsp.servers.s.cmd=\"Xab2\"@/p/.blit/init.lua:1");
    {
        const std::string got = read("blit.opt.lsp.enabled = false\nwhile true do end\n");
        check("an endless loop stopped, what it set before kept", got.substr(0, got.find(" ! ")), "lsp.enabled=false@/p/.blit/init.lua:1");
        check("and said", std::to_string(got.find("ran too long") != std::string::npos), "1");
    }
    {
        const std::string got = read("blit.opt.lsp.enabled = false\nwhile true do pcall(function() while true do end end) end\n");
        check("one that catches its own stop: stopped too", std::to_string(got.starts_with("lsp.enabled=false@/p/.blit/init.lua:1") && got.find("ran too long") != std::string::npos), "1");
    }
    {
        const std::string got = read("local t = {} for i = 1, 1e9 do t[i] = string.rep('x', 1000) .. i end");
        check("too much memory stopped, and said", std::to_string(got.starts_with(" ! ") && got.find("memory") != std::string::npos), "1");
    }
    {
        const std::string got = read("blit.opt.lsp.enabled = false\nthis is not lua\n");
        check("a syntax error: nothing set (nothing ran), and said", std::to_string(got.starts_with(" ! ") && got.find("init.lua:2") != std::string::npos), "1");
    }
    {
        const std::string got = read("blit.opt.lsp.enabled = true\nerror('boom')\nblit.opt.lsp.timeout_ms = 1\n");
        check("an error: what was set before it", got.substr(0, got.find(" ! ")), "lsp.enabled=true@/p/.blit/init.lua:1");
        check("and the error", std::to_string(got.find("boom") != std::string::npos), "1");
    }
    {
        const std::string got = read("blit.opt.lsp.servers.z = {cmd = function() end}");
        check("a value that is no setting's said", std::to_string(got.find("lsp.servers.z.cmd: a setting is") != std::string::npos), "1");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("ok\n");
    return failed ? 1 : 0;
}
