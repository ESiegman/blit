// An App Designer app's code changed and written back (mlapp.hpp), and what
// that is made of: files in a zip replaced (zipedit.hpp), values in a
// MAT-file (matedit.hpp). The apps are made here, laid out as App Designer's
// are; none was saved by MATLAB.
#include <zlib.h>

#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "archive.hpp"
#include "matedit.hpp"
#include "mlapp.hpp"
#include "zipedit.hpp"

using namespace blit;

// (archive.cpp's extracting writes files: nothing here extracts.)
namespace blit {
bool fs_mkdirs(const std::string&, std::string* why) { return *why = "not in this test", false; }
bool fs_write(const std::string&, std::string_view, std::string* why, unsigned) { return *why = "not in this test", false; }
}  // namespace blit

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "yes" : "no", "yes"); }

using Files = std::vector<std::pair<std::string, std::string>>;

static void le(std::string& b, u64 v, int n) {
    for (int i = 0; i < n; ++i) b += static_cast<char>(v >> (8 * i) & 0xFF);
}

static std::string zip_of(const Files& files, const std::string& comment = "") {
    std::string out, dir;
    for (const auto& [name, bytes] : files) {
        const u64 at = out.size();
        std::string head;
        le(head, 20, 2), le(head, 0, 2), le(head, 0, 2), le(head, 0x6000, 2), le(head, 0x5821, 2);
        le(head, crc32(0, reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uInt>(bytes.size())), 4);
        le(head, bytes.size(), 4), le(head, bytes.size(), 4), le(head, name.size(), 2), le(head, 0, 2);
        out += "PK\3\4" + head + name + bytes;
        dir += "PK\1\2";
        le(dir, 20, 2);
        dir += head;
        le(dir, 0, 2), le(dir, 0, 2), le(dir, 0, 2), le(dir, 0, 4), le(dir, at, 4);
        dir += name;
    }
    const u64 at = out.size();
    out += dir + "PK\5\6";
    le(out, 0, 4), le(out, files.size(), 2), le(out, files.size(), 2), le(out, dir.size(), 4), le(out, at, 4), le(out, comment.size(), 2);
    return out + comment;
}

static std::string file_in(const std::string& zip, const std::string& path) {
    Archive a;
    std::string why, out;
    if (!archive_read(zip, "a.zip", &a, &why)) return "no zip: " + why;
    for (const ArchiveEntry& e : a.entries)
        if (e.path == path) return archive_take(a, e, &out, &why) ? out : "not read: " + why;
    return "not there";
}

// A MAT-file's elements.
static std::string element(u32 type, std::string_view bytes) {
    std::string out;
    le(out, type, 4), le(out, bytes.size(), 4);
    out += bytes;
    if (type != 15)
        while (out.size() % 8) out += '\0';
    return out;
}
static std::string matrix(u8 cls, u32 rows, u32 cols, const std::string& name, const std::string& rest) {
    std::string flags, dims;
    le(flags, cls, 4), le(flags, 0, 4), le(dims, rows, 4), le(dims, cols, 4);
    return element(14, element(6, flags) + element(5, dims) + element(1, name) + rest);
}
static std::string chars(std::string_view ascii) {
    std::string wide;
    for (const char c : ascii) le(wide, static_cast<u8>(c), 2);
    return matrix(4, ascii.empty() ? 0 : 1, static_cast<u32>(ascii.size()), "", element(4, wide));
}
static std::string cells(const std::vector<std::string>& lines, bool row) {
    std::string kids;
    for (const std::string& l : lines) kids += chars(l);
    const u32 n = static_cast<u32>(lines.size());
    return matrix(1, row ? 1 : n, row ? n : 1, "", kids);
}
// (values: element by element, each its fields in order)
static std::string record(const std::string& name, const std::vector<std::string>& fields, const std::vector<std::string>& values) {
    std::string len, names, kids;
    le(len, 32, 4);
    for (const std::string& f : fields) names += f + std::string(32 - f.size(), '\0');
    for (const std::string& v : values) kids += v;
    return matrix(2, 1, static_cast<u32>(values.size() / fields.size()), name, element(5, len) + element(1, names) + kids);
}
static std::string packed(const std::string& bytes) {
    uLongf n = compressBound(static_cast<uLong>(bytes.size()));
    std::string z(n, '\0');
    compress(reinterpret_cast<Bytef*>(z.data()), &n, reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size()));
    z.resize(n);
    return element(15, z);
}
static u64 subsystem_of(const std::string& mat) {
    u64 v = 0;
    for (size_t i = 8; i-- > 0;) v = v << 8 | static_cast<u8>(mat[116 + i]);
    return v;
}
static const std::string kSubsystem = "what MATLAB keeps of its objects, not read here";
static std::string mat_of(const std::string& code) {
    std::string out = "MATLAB 5.0 MAT-file, Platform: GLNXA64";
    out.resize(116, ' ');
    const std::string components = packed(matrix(4, 1, 4, "components", element(4, std::string("a\0b\0c\0d\0", 8))));
    const std::string sub = packed(matrix(9, 1, static_cast<u32>(kSubsystem.size()), "", element(2, kSubsystem)));
    const std::string var = packed(code);
    le(out, 128 + components.size() + var.size(), 8);
    out += std::string("\0\1IM", 4);
    return out + components + var + sub;
}

struct Made {
    bool row = false;                 // (R2023a on: lines as a row of cells)
    std::string release = "R2024b";
    std::string extra;                // a field of the model not known here
    std::string own = "    properties (Access = private)\n        Count = 0 % presses\n    end\n    \n    methods (Access = private)\n        \n        function show(app, n)\n            app.Label.Text = string(n);\n        end\n    end";
    std::string push = "            app.Count = app.Count + 1;\n            show(app, app.Count);";
    std::string model_push = push;
};
static std::vector<std::string> lines_of(const std::string& s) {
    std::vector<std::string> out(1);
    for (const char c : s) {
        if (c == '\n') out.emplace_back();
        else out.back() += c;
    }
    return out;
}
static std::string class_of(const Made& m) {
    return "classdef counter < matlab.apps.AppBase\n\n    % Properties that correspond to app components\n    properties (Access = public)\n        UIFigure  matlab.ui.Figure\n        Button    matlab.ui.control.Button\n    end\n\n" +
           (m.own.empty() ? std::string("    \n") : "    \n" + m.own + "\n    \n") +
           "\n    % Callbacks that handle component events\n    methods (Access = private)\n\n        % Code that executes after component creation\n        function startupFcn(app)\n            show(app, 0);\n        end\n\n"
           "        % Button pushed function: Button\n        function ButtonPushed(app, event)\n" +
           m.push + (m.push.empty() ? "" : "\n") +
           "        end\n    end\n\n    % Component initialization\n    methods (Access = private)\n\n        % Create UIFigure and components\n        function createComponents(app)\n            app.UIFigure = uifigure('Visible', 'off');\n        end\n    end\n\n"
           "    % App creation and deletion\n    methods (Access = public)\n\n        % Construct app\n        function app = counter\n            createComponents(app)\n        end\n\n        % Code that executes before app deletion\n        function delete(app)\n            delete(app.UIFigure)\n        end\n    end\nend";
}
static const std::string kXmlA = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><w:document><w:body><w:p><w:r><w:t><![CDATA[", kXmlB = "]]></w:t></w:r></w:p></w:body></w:document>";
static std::string app_of(const Made& m) {
    std::vector<std::string> fields = {"ClassName", "EditableSectionCode", "Callbacks", "StartupCallback"};
    std::vector<std::string> values = {chars("counter"), m.own.empty() ? matrix(1, 0, 0, "", "") : cells(lines_of(m.own), m.row),
                                       record("", {"Name", "Code"}, {chars("ButtonPushed"), m.model_push.empty() ? cells({""}, m.row) : cells(lines_of(m.model_push), m.row)}),
                                       record("", {"Name", "Code"}, {chars("startupFcn"), cells({"            show(app, 0);"}, m.row)})};
    if (!m.extra.empty()) fields.push_back(m.extra), values.push_back(chars("x"));
    return zip_of({{"[Content_Types].xml", "<Types/>"},
                   {"appdesigner/appModel.mat", mat_of(record("code", fields, values))},
                   {"matlab/document.xml", kXmlA + class_of(m) + kXmlB},
                   {"metadata/mwcorePropertiesReleaseInfo.xml", "<MathWorks_version_info><version>24.2</version><release>" + m.release + "</release></MathWorks_version_info>"},
                   {"metadata/appScreenshot.png", std::string("\x89PNG\0\1", 6)}},
                  "a comment");
}

static MlappCode read(const std::string& bytes) {
    MlappCode app;
    std::string why;
    if (!mlapp_read(bytes, &app, &why)) app.locked = "not read: " + why;
    return app;
}
static std::vector<std::string> texts(const MlappCode& app) {
    std::vector<std::string> out;
    for (const MlappPart& p : app.parts) out.push_back(app.text.substr(p.a, p.b - p.a));
    return out;
}
static std::string names(const MlappCode& app) {
    std::string out;
    for (const MlappPart& p : app.parts) out += (p.name.empty() ? std::string("own") : p.name) + (p.made ? "+ " : " ");
    return out;
}
static std::string write(const MlappCode& app, const std::vector<std::string>& parts) {
    std::string out, why;
    return mlapp_write(app, parts, &out, &why) ? out : "refused: " + why;
}
static std::string model_line(const std::string& zip, const char* of, size_t n, bool* row) {
    MatVar v;
    std::string why;
    if (!mat_var(file_in(zip, "appdesigner/appModel.mat"), "code", &v, &why)) return "no model: " + why;
    const MatNode* node = v.root.field(of);
    if (node && node->cls == 2) node = node->field("Code");
    std::vector<std::string> lines;
    if (!node || !node->lines(&lines)) return "no lines";
    *row = node->dims[0] == 1;
    return n < lines.size() ? lines[n] : "no such line";
}

static void zips() {
    const std::string zip = zip_of({{"a.txt", "one"}, {"b.txt", "two"}, {"c.txt", "three"}}, "said");
    std::string out, why;
    check("a file in a zip replaced", zip_put(zip, {{"b.txt", std::string(5000, 'x')}}, &out, &why));
    check("it is the new one", file_in(out, "b.txt") == std::string(5000, 'x'));
    check("the others as they were", file_in(out, "a.txt") + file_in(out, "c.txt"), "onethree");
    check("the first is byte for byte", out.starts_with(zip.substr(0, 30 + 5 + 3)));
    check("the comment stays", out.ends_with("said"));
    check("a file it does not have", !zip_put(zip, {{"d.txt", ""}}, &out, &why) && out.empty() && !why.empty());
    check("one it has twice", !zip_put(zip_of({{"a", "1"}, {"a", "2"}}), {{"a", "3"}}, &out, &why));
    check("no zip", !zip_put("nothing", {{"a", "3"}}, &out, &why));
    for (size_t n = 0; n < zip.size(); ++n) zip_put(std::string_view(zip).substr(0, n), {{"b.txt", "x"}}, &out, &why);
}

static void models() {
    const std::string mat = mat_of(record("code", {"ClassName", "Other"}, {chars("counter"), matrix(6, 1, 1, "", element(9, "12345678"))}));
    MatVar v;
    std::string out, why;
    check("a variable found", mat_var(mat, "code", &v, &why));
    check("a field's text", v.root.field("ClassName") ? v.root.field("ClassName")->text : "none", "counter");
    const std::string wide = "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x99\x82";  // (é, €, and one past 16 bits)
    check("written", mat_put(mat, v, {{v.root.field("ClassName"), mat_lines_element({wide, "", "two"}, false), ""}, {&v.root, mat_lines_element({"new"}, true), "Added"}}, &out, &why));
    MatVar back;
    std::vector<std::string> lines, added;
    check("read again", mat_var(out, "code", &back, &why) && back.root.field("ClassName")->lines(&lines) && back.root.field("Added") && back.root.field("Added")->lines(&added));
    check("its lines", lines == std::vector<std::string>{wide, "", "two"} && added == std::vector<std::string>{"new"});
    check("a value not read here stays", back.bytes.find("12345678") != std::string::npos);
    const u64 was = subsystem_of(mat), now = subsystem_of(out);
    check("MATLAB's own part moved, and the header with it", was != now && mat.substr(was) == out.substr(now));
    check("the variable before it stays", mat.substr(128, 40), out.substr(128, 40));
    std::string lost = mat;
    lost[116] = static_cast<char>(lost[116] + 8);
    check("a header that points nowhere is refused", mat_var(lost, "code", &v, &why) && !mat_put(lost, v, {{v.root.field("ClassName"), mat_lines_element({"x"}, true), ""}}, &out, &why));
    check("no such variable", !mat_var(mat, "nothing", &v, &why));
    for (size_t n = 0; n < mat.size(); ++n) mat_var(std::string_view(mat).substr(0, n), "code", &v, &why);
}

static void apps() {
    for (const bool row : {false, true}) {
        Made made;
        made.row = row;
        const std::string zip = app_of(made);
        const MlappCode app = read(zip);
        check("editable", app.locked, "");
        check("its class and release", app.class_name + " " + app.release, "counter R2024b");
        check("the text is the class", app.text == class_of(made));
        check("its parts", names(app), "own startupFcn ButtonPushed ");
        std::vector<std::string> parts = texts(app);
        if (parts.size() != 3) return;
        check("a callback's body", parts[2], made.push);
        check("nothing changed: the same file", write(app, parts) == zip);
        parts[2] = "            app.Count = app.Count + 10;\n\n            % \xC3\xA9";
        const std::string out = write(app, parts);
        const MlappCode back = read(out);
        check("changed, read again", back.locked + (texts(back) == parts ? "same" : "other"), "same");
        std::string text = app.text;
        text.replace(text.find(made.push), made.push.size(), parts[2]);
        check("the class is changed there only", back.text == text);
        bool as = !row;
        check("so is the model", model_line(out, "Callbacks", 0, &as), "            app.Count = app.Count + 10;");
        check("in the same kind of cells", as == row);
        for (const char* f : {"[Content_Types].xml", "metadata/mwcorePropertiesReleaseInfo.xml", "metadata/appScreenshot.png"}) check(f, file_in(out, f) == file_in(zip, f));
        const std::string mat = file_in(out, "appdesigner/appModel.mat"), old = file_in(zip, "appdesigner/appModel.mat");
        check("MATLAB's objects as they were", mat.substr(subsystem_of(mat)) == old.substr(subsystem_of(old)));
        parts = texts(app);
        parts[0] += "\n    methods (Access = public)\n        function reset(app)\n            app.Count = 0;\n        end\n    end\n";
        check("a function added to the app's own", texts(read(write(app, parts))) == parts);
        parts[2].clear();
        const MlappCode emptied = read(write(app, parts));
        check("a callback emptied", emptied.locked + names(emptied), "own startupFcn ButtonPushed ");
        parts = texts(app);
        parts[2] = "            disp(']]>')";
        check("what would end the code early is refused", write(app, parts).starts_with("refused: ButtonPushed: \"]]>\""));
        parts[2] = "        end\n        function more(app)";
        check("a body that ends its function: kept as typed, in both copies", texts(read(write(app, parts))) == parts);
        parts[2] = "x\x01";
        check("a control character", write(app, parts).starts_with("refused: "));
    }

    Made made;
    made.own.clear(), made.push.clear(), made.model_push.clear();
    const MlappCode bare = read(app_of(made));
    check("an app with nothing written yet", bare.locked + names(bare), "own startupFcn ButtonPushed+ ");
    std::vector<std::string> parts = texts(bare);
    check("left so: the same file", write(bare, parts) == app_of(made));
    if (parts.size() == 3) {
        parts[0] = "    properties\n        N = 1\n    end";
        parts[2] = "            disp(1)";
        check("written in", texts(read(write(bare, parts))) == parts);
    }

    made = {};
    made.release = "R2027a";
    check("a later MATLAB's", read(app_of(made)).locked, "MATLAB R2027a saved it, and blit knows apps up to R2026b");
    check("its code is shown", read(app_of(made)).text == class_of(made));
    check("not written", write(read(app_of(made)), {}).starts_with("refused: "));
    made.release = "R2026b";
    check("the newest known", read(app_of(made)).locked, "");
    made.release = "";
    check("none said", read(app_of(made)).locked, "it does not say which MATLAB saved it");
    made = {};
    made.extra = "NewCode";
    check("a field not known", read(app_of(made)).locked, "its model has a \"NewCode\", which blit does not know");
    made = {};
    made.model_push = "            app.Count = 5;";
    check("the two copies differ", read(app_of(made)).locked, "its two copies of the code differ (ButtonPushed)");
    made.push = made.model_push + "  ";
    check("spaces at a line's end do not count", read(app_of(made)).locked, "");
    MlappCode none;
    std::string why;
    check("no app", !mlapp_read("nothing", &none, &why) && !why.empty());
    check("another zip", !mlapp_read(zip_of({{"a", "b"}}), &none, &why) && why.starts_with("not an App Designer app"));
}

// An edit of a text, asked about and then made.
static std::string edited(const MlappCode& app, std::string text, u64 at, u64 remove, const std::string& put, std::string* after = nullptr) {
    MlappPlaces p;
    p.reset(app);
    text.replace(at, remove, put);
    std::vector<std::pair<u64, u64>> now;
    if (!p.moved(at, at + remove, at + put.size(), text.size(), [&](u64 a, u64 n) { return text.substr(a, n); }, &now)) return "refused";
    std::string out;
    for (const auto& [a, b] : now) out += "[" + text.substr(a, b - a) + "]";
    if (after) *after = text;
    return out;
}

static void places() {
    Made made;
    made.own = "    properties\n    end", made.push = made.model_push = "            one;\n            two;";
    const MlappCode app = read(app_of(made));
    const std::string& t = app.text;
    if (app.parts.size() != 3) return check("three parts", names(app) + app.locked, "");
    const MlappPart& push = app.parts[2];
    MlappPlaces p;
    p.reset(app);
    check("in a part, at its ends, outside", p.part_at(push.a) == 2 && p.part_at(push.b) == 2 && p.part_at(push.a - 1) == -1 && p.part_at(push.b + 1) == -1 && p.part_at(0) == -1);
    const std::string head = "[\n    \n    properties\n    end\n    \n][            show(app, 0);]";
    check("typed in a callback", edited(app, t, push.b, 0, "x"), head + "[            one;\n            two;x]");
    check("its first line taken out", edited(app, t, push.a, 17, ""), head + "[            two;]");
    check("its last line and the newline before", edited(app, t, push.a + 16, 17, ""), head + "[            one;]");
    check("its last line and the newline after", edited(app, t, push.a + 17, 17, ""), head + "[            one;]");
    check("the function's line changed", edited(app, t, push.a - 3, 1, "x"), "refused");
    check("the function's end taken out", edited(app, t, push.b, 12, ""), "refused");
    check("all of it", edited(app, t, 0, t.size(), ""), "refused");
    check("typed at the very start", edited(app, t, 0, 0, "x"), "refused");
    std::string next = t;
    next.replace(push.a, push.b - push.a, "            three;");
    check("the whole text put in again, a callback changed", edited(app, t, 0, t.size(), next), head + "[            three;]");
    next.replace(next.find("createComponents"), 6, "delete");
    check("and with App Designer's part changed", edited(app, t, 0, t.size(), next), "refused");
}

int main() {
    zips();
    models();
    apps();
    places();
    if (!failed) std::printf("mlapp: ok\n");
    return failed ? 1 : 0;
}
