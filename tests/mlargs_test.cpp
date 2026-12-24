// MATLAB's functions read by their arguments blocks (mlargs.hpp): in a
// function's file, a class, packages; the call at a place, which argument is
// typed there, and the names and values that may be.
#include <cstdio>
#include <string>

#include "mlargs.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static const char* const kResize = R"(function out = resize(im, scale, tag, opts)
    % RESIZE  Scale a picture.
    %   More of it.
    arguments (Input)
        im (:,:) double
        scale (1,1) double {mustBePositive} = 2   % how much larger
        tag {mustBeMember(tag, {'a b', 'c'})} = 'c'
        % how it is done
        opts.Mode (1,1) string ...
            {mustBeMember(opts.Mode, ["fast", "good"])} = "fast"
        opts.Clip logical = true
        opts.Level Level = Level.Low
        opts.?pkg.Style
    end
    arguments (Output)
        out (:,:) double
    end
    out = im * scale;
end
function r = helper(a, varargin)
    r = a;
end
)";
static const char* const kShape = R"(classdef (Sealed) Shape < handle & Base
    % SHAPE  A shape.
    properties
        Width (1,1) double = 1
        Unit string {mustBeMember(Unit, ["mm", "in"])} = "mm"
    end
    properties (SetAccess = private)
        Hidden1
    end
    properties (Constant)
        Sides = 4
    end
    methods
        function obj = Shape(width, opts)
            arguments
                width (1,1) double
                opts.Unit string {mustBeMember(opts.Unit, ["mm", "in"])} = "mm"
            end
            if width > 1, obj.Width = width; end
        end
        function a = area(obj, scale, how)
            % AREA - Its area.
            arguments
                obj
                scale (1,1) double = 1
                how string {mustBeMember(how, ["exact", "rough"])} = "exact"
            end
            a = obj.Width * scale;
        end
    end
    methods (Static)
        function s = make(kind)
            arguments
                kind string {mustBeMember(kind, ["round", "square"])}
            end
            s = Shape(1);
        end
    end
end
)";

static MlProject project() {
    MlProject p;
    auto add = [&](const char* path, std::string_view text) {
        MlEntry e = matlab_entry(path);
        e.file = std::make_shared<const MlFile>(matlab_outline(text));
        p.add(std::move(e));
    };
    add("/w/resize.m", kResize);
    add("/w/lib/Shape.m", kShape);
    add("/w/lib/Base.m", "classdef Base\n methods\n  function n = count(obj, by)\n   arguments\n    obj\n    by double {mustBeMember(by, [1 2 3])}\n   end\n  end\n end\nend\n");
    add("/w/Level.m", "classdef Level\n enumeration\n  Low, High\n  Mid (3)\n end\nend\n");
    add("/w/+pkg/Style.m", "classdef Style\n properties\n  LineWidth double\n  Colour string\n end\nend\n");
    add("/w/+pkg/+sub/scale.m", "function y = scale(x, k)\narguments\n x double\n k double {mustBeMember(k,[1 10])} = 1\nend\ny = x*k;\nend\n");
    add("/w/+pkg/@Tank/Tank.m", "classdef Tank\n methods\n  function t = Tank(size)\n  arguments\n size double\n end\n  end\n end\nend\n");
    add("/w/+pkg/@Tank/fill.m", "function fill(t, level)\narguments\n t\n level string {mustBeMember(level,[\"half\",\"full\"])}\nend\nend\n");
    add("/w/lib/private/inner.m", "function inner(a)\narguments\n a double\nend\nend\n");
    return p;
}

// The | taken out of a text: where it was.
static size_t place(std::string* text) {
    const size_t c = text->find('|');
    text->erase(c, 1);
    return c;
}

static std::string params(const MlFunction& f) {
    std::string s;
    for (const MlParam& p : f.params) {
        s += (s.empty() ? "" : "; ") + (p.group.empty() ? "" : p.group + ".") + p.name + (p.optional ? "?" : "") + (p.repeating ? "+" : "") + " " + p.size + p.type;
        for (const std::string& v : p.values) s += "|" + v;
    }
    return s;
}

static std::string found(std::string text, const std::string& path = "/w/main.m") {
    const size_t at = place(&text);
    const MlProject all = project();
    const std::optional<MlCall> c = matlab_call(text, at);
    if (!c) return "no call";
    const auto front = std::make_shared<const MlFile>(matlab_outline(text));
    const MlFound f = matlab_find(all, path, front, text, *c);
    if (!f) return c->name + ": none";
    return f.path + ":" + f.fn->name + (f.bound ? " on an object" : "");
}
static std::string hint(std::string text, const std::string& path = "/w/main.m") {
    const size_t at = place(&text);
    const MlProject all = project();
    const std::optional<MlCall> c = matlab_call(text, at);
    if (!c) return "no call";
    const auto front = std::make_shared<const MlFile>(matlab_outline(text));
    const MlFound f = matlab_find(all, path, front, text, *c);
    if (!f) return "none";
    const MlHint h = matlab_hint(matlab_whole(all, f), f.bound, *c);
    std::string s = h.label.substr(0, h.from) + "<" + h.label.substr(h.from, h.to - h.from) + ">" + h.label.substr(h.to);
    for (const std::string& a : h.about) s += " / " + a;
    return s;
}
// What is offered, and the line with the first of it taken.
static std::string offers(std::string text, bool asked = false, const std::string& path = "/w/main.m") {
    const size_t at = place(&text);
    const MlProject all = project();
    const std::optional<MlCall> c = matlab_call(text, at);
    if (!c) return "no call";
    const auto front = std::make_shared<const MlFile>(matlab_outline(text));
    const MlFound f = matlab_find(all, path, front, text, *c);
    if (!f) return "none";
    u64 from = 0;
    u32 tail = 0;
    const std::vector<MlOffer> some = matlab_offers(matlab_whole(all, f), f.bound, *c, text, at, asked, &from, &tail);
    if (some.empty()) return "nothing";
    std::string s;
    for (const MlOffer& o : some) s += (s.empty() ? "" : " ") + o.label;
    std::string taken = text.substr(0, from) + some[0].insert + text.substr(at + tail);
    return s + " -> " + taken.substr(taken.rfind('\n', from) == std::string::npos ? 0 : taken.rfind('\n', from) + 1);
}

int main() {
    // A line's code, and where its comment starts.
    auto code = [](std::string_view l) { return std::string(l.substr(0, matlab_code_end(l))); };
    check("comment", code("x = 1; % one"), "x = 1; ");
    check("percent in a text", code("fprintf('%d', x') % y"), "fprintf('%d', x') ");
    check("percent in a string", code("s = \"50%\"; % y"), "s = \"50%\"; ");
    check("transposed", code("a = b' * c'; % '"), "a = b' * c'; ");
    check("doubled quote", code("s = 'it''s 5%'; % z"), "s = 'it''s 5%'; ");
    check("carried on", code("f(a, ... more"), "f(a, ");
    check("no text end", code("s = 'abc % d"), "s = 'abc % d");

    // A function's file.
    const MlFile r = matlab_outline(kResize);
    check("functions", std::to_string(r.functions.size()), "2");
    check("name and help", r.functions[0].name + ": " + r.functions[0].help, "resize: Scale a picture.");
    check("arguments", params(r.functions[0]),
          "im (:,:)double; scale? (1,1)double; tag? |a b|c; opts.Mode? (1,1)string|fast|good; opts.Clip? logical|true|false; opts.Level? Level");
    check("notes", r.functions[0].params[1].note + ", " + r.functions[0].params[3].note, "how much larger, how it is done");
    check("the rest of a class's properties", r.functions[0].props_of[0], "pkg.Style");
    check("no block", params(r.functions[1]) + (r.functions[1].block ? " block" : ""), "a ; varargin+ ");

    // A class.
    const MlFile s = matlab_outline(kShape);
    std::string all = s.cls + " <";
    for (const std::string& x : s.supers) all += " " + x;
    for (const MlFunction& f : s.functions) all += ", " + f.name + (f.method ? "" : " no method") + (f.fixed ? " static" : "");
    for (const MlParam& p : s.props) all += ", ." + p.name;
    check("class", all, "Shape < handle Base, Shape, area, make static, .Width, .Unit");
    const MlFile lv = matlab_outline("classdef Level\n enumeration\n  Low, High\n  Mid (3)\n end\nend\n");
    check("enumeration", std::to_string(lv.enums.size()) + lv.enums[2], "3Mid");
    check("a block comment", params(matlab_outline("function f(x)\n%{\narguments\n y double\nend\n%}\narguments\n x single\nend\n").functions[0]), "x single");
    check("a variable called arguments", params(matlab_outline("function f(x)\narguments = 3;\nend\n").functions[0]), "x ");
    check("a call half typed before it", std::to_string(matlab_outline("q(\n\nfunction q(n)\nx = f([1\nend\nfunction r(n)\nend\n").functions.size()), "2");
    check("repeating", hint("function g(a, b, c)\narguments\n a double\nend\narguments (Repeating)\n b double\n c string {mustBeMember(c,[\"u\",\"v\"])}\nend\nend\nfunction h()\ng(1, 2, \"u\", 3, |)"),
          "g(a, b..., <c...>) / c string {mustBeMember(c,[\"u\",\"v\"])}");

    // The files' names.
    check("package", matlab_entry("/w/+a/+b/fn.m").name() + " in " + matlab_entry("/w/+a/+b/fn.m").folder, "a.b.fn in /w");
    check("class folder", matlab_entry("/w/+a/@C/fn.m").name(), "a.C.fn");
    check("private", matlab_entry("/w/+a/private/fn.m").name() + " " + matlab_entry("/w/+a/private/fn.m").inside, "fn /w/+a");

    // Which function a call is of.
    check("a function", found("y = resize(|)"), "/w/resize.m:resize");
    check("a local one first", found("y = resize(|)\nfunction resize(z)\nend\n"), "/w/main.m:resize");
    check("a package's", found("y = pkg.sub.scale(1, |)"), "/w/+pkg/+sub/scale.m:scale");
    check("imported", found("import pkg.sub.*\ny = scale(1, |)"), "/w/+pkg/+sub/scale.m:scale");
    check("imported by name", found("import pkg.sub.scale\ny = scale(1, |)"), "/w/+pkg/+sub/scale.m:scale");
    check("not imported", found("y = scale(1, |)"), "scale: none");
    check("a constructor", found("s = Shape(|"), "/w/lib/Shape.m:Shape");
    check("a class folder's constructor", found("t = pkg.Tank(|"), "/w/+pkg/@Tank/Tank.m:Tank");
    check("static", found("s = Shape.make(|"), "/w/lib/Shape.m:make");
    check("made on the same line", found("s = Shape(3); a = s.area(|)"), "/w/lib/Shape.m:area on an object");
    check("an object's method", found("s = Shape(3);\na = s.area(|)"), "/w/lib/Shape.m:area on an object");
    check("a method on its object", found("s = Shape(3);\na = area(s, |)"), "/w/lib/Shape.m:area");
    check("inherited", found("s = Shape(3);\na = s.count(|)"), "/w/lib/Base.m:count on an object");
    check("a class folder's method", found("t = pkg.Tank(3);\nt.fill(|)"), "/w/+pkg/@Tank/fill.m:fill on an object");
    check("an argument's class", found("function f(s)\narguments\n s (1,1) Shape\nend\ns.area(|)"), "/w/lib/Shape.m:area on an object");
    check("a variable, not the function", found("resize = [1 2 3];\ny = resize(|)"), "resize: none");
    check("another function's variable", found("function a()\nresize = 1;\nend\nfunction b()\nresize(|)\nend"), "/w/resize.m:resize");
    check("private seen", found("inner(|)", "/w/lib/x.m"), "/w/lib/private/inner.m:inner");
    check("private not seen", found("inner(|)"), "inner: none");
    std::string in_class = kShape;
    in_class.replace(in_class.find("a = obj.Width * scale;"), 22, "a = obj.area(|);");
    check("its own method", found(in_class, "/w/lib/Shape.m"), "/w/lib/Shape.m:area on an object");
    check("a declaration", found("function y = resize(|)"), "no call");
    check("a condition", found("if (|x)"), "no call");
    check("a comment", found("y = resize(1, % a|"), "no call");
    check("after the call", found("y = resize(1) + |"), "no call");
    check("inside another", found("y = resize(pkg.sub.scale(1, |2), 3)"), "/w/+pkg/+sub/scale.m:scale");

    // The argument typed.
    check("first", hint("y = resize(|)"), "out = resize(<im>, [scale], [tag], Mode=, Clip=, Level=, LineWidth=, Colour=) / im (:,:) double / Scale a picture.");
    check("second", hint("y = resize(x, |)"), "out = resize(im, <[scale]>, [tag], Mode=, Clip=, Level=, LineWidth=, Colour=) / scale (1,1) double {mustBePositive} = 2 / how much larger / Scale a picture.");
    check("in brackets", hint("s = Shape([1 |2])"), "obj = Shape(<width>, Unit=) / width (1,1) double");
    check("on another line", hint("s = Shape(1, ...\n  Unit=|)"), "obj = Shape(width, <Unit=>) / Unit string {mustBeMember(opts.Unit, [\"mm\", \"in\"])} = \"mm\"");
    check("the older way", hint("s = Shape(1, 'Unit', |)"), "obj = Shape(width, <Unit=>) / Unit string {mustBeMember(opts.Unit, [\"mm\", \"in\"])} = \"mm\"");
    check("without its object", hint("s = Shape(1);\ns.area(1, |)"), "a = area([scale], <[how]>) / how string {mustBeMember(how, [\"exact\", \"rough\"])} = \"exact\" / Its area.");
    check("with its object", hint("s = Shape(1);\narea(s, |1)"), "a = area(obj, <[scale]>, [how]) / scale (1,1) double = 1 / Its area.");

    // What may go there.
    check("a value", offers("s = Shape.make(|)"), "round square -> s = Shape.make(\"round\")");
    check("begun", offers("s = Shape.make(\"sq|\")"), "square -> s = Shape.make(\"square\")");
    check("in its own quotes", offers("s = Shape.make('sq|')"), "square -> s = Shape.make('square')");
    check("not closed", offers("s = Shape.make(\"r|)"), "round square -> s = Shape.make(\"round\")");
    check("without quotes", offers("s = Shape.make(ro|)"), "round -> s = Shape.make(\"round\")");
    check("it is all there", offers("s = Shape.make(\"round|\")"), "nothing");
    check("numbers", offers("pkg.sub.scale(1, |)"), "1 10 -> pkg.sub.scale(1, 1)");
    check("on an object", offers("t = pkg.Tank(3);\nt.fill(|)"), "half full -> t.fill(\"half\")");
    check("names, once begun", offers("resize(x, 2, M|)"), "Mode= -> resize(x, 2, Mode=)");
    check("not by themselves while a place is left", offers("resize(x, |)"), "nothing");
    check("names asked for", offers("resize(x, |)", true), "Mode= Clip= Level= LineWidth= Colour= -> resize(x, Mode=)");
    check("only names left", offers("Shape(3, |)"), "Unit= -> Shape(3, Unit=)");
    check("not before what it needs", offers("Shape(U|)"), "nothing");
    check("a name's values", offers("resize(x, Mode=|)"), "fast good -> resize(x, Mode=\"fast\")");
    check("the older way's values", offers("resize(x, 'Mode', 'g|')"), "good -> resize(x, 'Mode', 'good')");
    check("the older way's names", offers("resize(x, 1, 'c', 'Cl|')"), "Clip -> resize(x, 1, 'c', 'Clip', )");
    check("given already", offers("resize(x, Mode=\"fast\", |)"), "Clip= Level= LineWidth= Colour= -> resize(x, Mode=\"fast\", Clip=)");
    check("given after it", offers("resize(x, |, Mode=\"fast\")", true), "Clip= Level= LineWidth= Colour= -> resize(x, Clip=, Mode=\"fast\")");
    check("an enumeration", offers("resize(x, Level=|)"), "Level.Low Level.High Level.Mid -> resize(x, Level=Level.Low)");
    check("true or false", offers("resize(x, Clip=f|)"), "false -> resize(x, Clip=false)");
    check("in a matrix", offers("Shape.make([|])"), "nothing");
    check("an expression", offers("Shape.make(a + r|)"), "nothing");

    const std::optional<MlCall> name = matlab_name_at("y = pkg.sub.scale(1);", 13);
    check("the name at a place", name ? name->name : "none", "pkg.sub.scale");
    check("in a text there is none", matlab_name_at("y = 'resize';", 7) ? "one" : "none", "none");

    // Whatever it is given, cut anywhere.
    for (const std::string_view t : {std::string_view(kResize), std::string_view(kShape), std::string_view("f(a, [1 2; ...\n 'x], \"y\", {b(1).c, @(x) g(x)}, N=)")})
        for (size_t n = 0; n <= t.size(); ++n) {
            matlab_outline(t.substr(0, n));
            matlab_outline(t.substr(n));
            matlab_call(t, n);
            matlab_call(t.substr(0, n), n);
            matlab_name_at(t, n);
        }
    if (failed == 0) std::puts("mlargs: ok");
    return failed ? 1 : 0;
}
