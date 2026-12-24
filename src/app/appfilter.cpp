// Filters quantized (appfilter.hpp). What the variables of MATLAB and of a
// Python script are is filterread.hpp's, the rounding filterquant.hpp's,
// the text filterwrite.hpp's; here: the script run, the questions, and the
// two tabs: the response as a table with its plot, and the source.
#include "appfilter.hpp"

#include <unistd.h>

#include <cmath>
#include <memory>

#include "doc.hpp"
#include "filterquant.hpp"
#include "filterread.hpp"
#include "filterwrite.hpp"
#include "fsio.hpp"
#include "numbuf.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "tabletabs.hpp"
#include "vfs.hpp"

namespace blit {

namespace {

constexpr int kScriptMs = 120'000;

std::string last_line(std::string_view s) {
    s = str_trim(s);
    return std::string(s.substr(s.rfind('\n') + 1));  // (no newline: npos + 1, all of it)
}

// (Rounded to a millionth: a level's last digits are only the arithmetic's.)
NumColumn column(std::string name, std::vector<double> v) {
    NumColumn c;
    for (double& x : v) x = std::round(x * 1e6) / 1e6 + 0.0;
    c.name = std::move(name);
    c.span = NumBuf(NumType::kF64, std::string(reinterpret_cast<const char*>(v.data()), v.size() * sizeof(double))).span();
    return c;
}

struct Made {
    std::string why;  // (not made)
    std::string text, said;
    bool bad = false;
    FilterAsk ask;
    std::unique_ptr<NumTable> response;
};

Made filter_made(const FilterFound& f, const std::string& where, const std::string& typed) {
    Made m;
    QuantFilter q;
    m.ask.name = filter_name(f.filter.name);
    if (!filter_ask_parse(typed, &m.ask, &m.why) || !filter_quantize(f.filter, m.ask, &q, &m.why)) return m;
    const FilterResponse r = filter_response(q);
    m.said = filter_said(q, r, &m.bad);
    if (!filter_write(q, f.of + " of " + where, m.said, m.bad, &m.text, &m.why)) return m;
    std::vector<NumColumn> cols;
    cols.push_back(column(r.hertz ? "frequency (Hz)" : "frequency (1 is half the sample rate)", r.at));
    cols.push_back(column("before (dB)", r.before));
    cols.push_back(column("in " + m.ask.format.text() + " (dB)", r.after));
    m.response = std::make_unique<NumTable>(std::move(cols));
    return m;
}

}  // namespace

void FilterFeature::from_matlab() {
    matlab_.matlab_question("filters", {}, [this](const std::string& json, const std::string& why) {
        if (!why.empty()) return status_.notify("MATLAB's workspace: " + why, 1);
        std::vector<FilterFound> found;
        if (!filters_read(json, &found) || found.empty()) return status_.notify("No filter in MATLAB's workspace (a digitalFilter, b and a, a matrix of second-order sections, z, p and k, or an FIR filter's taps)", 1);
        choose(std::move(found), "MATLAB's workspace");
    });
}

void FilterFeature::from_python() {
    const std::string path = docs_.front_path();
    const Doc* const d = docs_.front_doc();
    if (d && d->has_own_text() && docs_.front_language() == "python") {
        if (is_remote(path)) return status_.notify("The script is on another machine, and is run on this one: copy it here first", 1);
        return python("script", docs_.front_text(), path);
    }
    status_.ask("Quantize a filter: a SciPy expression", expression_.empty() ? "signal.butter(4, 0.2, output='sos')" : expression_, [this](const std::string& typed) {
        if (str_trim(typed).empty()) return;
        expression_ = typed;
        python("expression", typed, {});
    });
}

void FilterFeature::python(const std::string& how, const std::string& text, const std::string& path) {
    const bool script = how == "script";
    const std::string where = script ? path.empty() ? std::string("the script") : std::string(path_base(path)) : text;
    const std::string out = cache_dir() + "/filters-" + std::to_string(::getpid()) + "-" + std::to_string(++runs_) + ".json";
    std::string top = workspace_.open_folder() && !is_remote(*workspace_.open_folder()) ? *workspace_.open_folder() : std::string();
    const std::string dir = !path.empty() ? std::string(path_dir(path)) : !top.empty() ? top : workspace_.default_workdir();
    if (top.empty()) top = dir;
    const std::string doing = script ? "Running " + where + " for its filters\xE2\x80\xA6" : "Asking SciPy for the filter\xE2\x80\xA6";
    status_.notify(doing);
    tasks_.job([this, how, text, path, script, where, out, dir, top, doing, find = python_.python_waiter()](std::stop_token stop) -> std::function<void()> {
        std::string py = find(dir, top), err, json, why;
        if (py.empty()) py = "python3";
        ProcessSpec p;
        p.argv = {"/bin/sh", "-c", "exec " + py + " \"$@\"", "sh", "-c", std::string(filter_python()), how, out, path};  // (py: words for a shell)
        p.cwd = dir, p.in = p.err = Stdio::kPipe, p.group = true;
        (void)fs_mkdirs(cache_dir(), &err);
        err.clear();
        std::string printed;
        const int status = process_run(std::move(p), &printed, kScriptMs, stop, text, &err);
        const bool read = fs_read(out, &json, 64u << 20);
        ::unlink(out.c_str());
        auto found = std::make_shared<std::vector<FilterFound>>();
        const bool list = read && filters_read(std::move(json), found.get());
        if (status == kProcessKilled) why = "still running after 2 minutes: stopped";
        else if (status != 0) why = err.empty() ? "it ended with status " + std::to_string(status) : last_line(err);
        return [this, found, script, where, why, list, doing] {
            status_.unnotify(doing);
            if (!list || found->empty()) {
                if (!why.empty()) return status_.notify((script ? where : std::string("SciPy")) + ": " + why, 1);
                return status_.notify(script ? "No filter among " + where + "'s variables (b and a, sections as output='sos' gives them, z, p and k, a dlti, or an FIR filter's taps)" : "That is no filter: b and a, sections, z, p and k, a dlti, or taps", 1);
            }
            if (!why.empty()) status_.notify(where + " stopped early, its filters until then are listed: " + why, 1);
            choose(std::move(*found), where);
        };
    });
}

void FilterFeature::choose(std::vector<FilterFound> found, const std::string& where) {
    if (found.size() == 1) return ask(found[0], where, options_);
    std::vector<std::string> rows, notes;
    for (const FilterFound& f : found) rows.push_back(f.of), notes.push_back(f.what);
    status_.choose("Quantize a filter", std::move(rows), [this, found, where](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) ask(found[static_cast<size_t>(i)], where, options_);
    });
    status_.find_notes(std::move(notes));
}

void FilterFeature::ask(const FilterFound& f, const std::string& where, const std::string& typed, const std::string& wrong) {
    std::string line = typed;
    if (wrong.empty()) {  // (the options as they were last time, this filter's name)
        FilterAsk start;
        std::string why;
        (void)filter_ask_parse(typed, &start, &why);
        start.name = filter_name(f.filter.name);
        line = start.text();
    }
    status_.ask("Quantize " + f.of + " (" + f.what + ")", line, [this, f, where](const std::string& answer) {
        if (!answer.empty()) make(f, where, answer);
    });
    status_.find_ask_footer(wrong.empty() ? "format=Q1.15, i18, f32 ...; as=c, verilog or vhdl; form=auto, sections or direct; scale=peak or none" : wrong, !wrong.empty());
}

void FilterFeature::make(const FilterFound& f, const std::string& where, const std::string& typed) {
    tasks_.job([this, f, where, typed](std::stop_token) -> std::function<void()> {
        auto m = std::make_shared<Made>(filter_made(f, where, typed));
        return [this, f, where, typed, m] {
            if (!m->why.empty()) return ask(f, where, typed, m->why);
            options_ = m->ask.text();
            // The source in a tab to save, the response in front of it.
            Doc* const d = docs_.new_tab();
            if (!d) return;
            d->ed.insert(m->text);
            d->ed.move_to(0, false);
            code_.set_language(*d, std::string(filter_language(m->ask.as)));
            docs_.vim_attach();
            views_.open_table("Response: " + m->ask.name, [m](std::stop_token, std::function<void()>, std::string*) -> std::unique_ptr<TableSource> { return std::move(m->response); }, {});
            if (Doc* const t = docs_.front_doc(); t && t->table) TableTabs::plot_when_read(*t->table, 0, {1, 2});
            status_.notify(m->said + ". Save its source, in the tab before this one, as " + filter_file(m->ask), m->bad ? 1 : 0);
            status_.redraw();
        };
    });
}

}  // namespace blit
