// Spelling (spell.hpp), in editor.spell_language's languages: the words of the comments and strings
// on show (as the syntax colours have them), of a Markdown file's text,
// or of all of a plain text file, checked on a thread of their own once
// the text and the view have been still a moment; each word not known
// underlined as a problem is. Option+Enter on one: its suggestions, or it
// added to the dictionary.
#include <algorithm>
#include <cctype>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "appspell.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "spell.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

struct SpellWork {
    struct Ask {
        u64 doc = 0, tag = 0;
        std::vector<std::pair<u64, std::string>> words;  // where each starts, and it
        std::unordered_set<std::string> code;             // (the names of the code on show, lowercased, the project's and the file's: words of its own, not misspelt)
    };
    struct Answer {
        u64 doc = 0, tag = 0;
        std::vector<std::pair<u64, u32>> wrong;  // where, and how long
    };
    std::mutex mu;
    std::condition_variable cv;
    std::deque<Ask> asks;
    std::vector<Answer> answers;
    bool quit = false, busy = false;
    std::atomic<int> ready{-1};  // the checker: -1 not known yet, 0 none, 1 there
    std::vector<std::string> languages;           // what is checked for (the main thread writes it, under mu: use())
    std::unordered_map<std::string, bool> known;  // (the worker's: each word's answer)
    std::jthread thread;  // (last: it ends before what it uses goes)

    explicit SpellWork(std::vector<std::string> first) : languages(std::move(first)) {
        thread = jthread_start([this] {
            std::vector<std::string> now;  // (the languages the checker has been told)
            bool english = false;
            for (;;) {
                Ask a;
                {
                    std::unique_lock lock(mu);
                    cv.wait(lock, [&] { return quit || !asks.empty() || now != languages; });
                    if (quit) return;
                    if (now != languages) {  // (at the start, and once the setting changes)
                        now = languages;
                        asks.clear();
                        lock.unlock();
                        spell_use(now);
                        known.clear();
                        english = spell_english(now);
                        const bool there = spell_ready();
                        lock.lock();
                        if (now == languages) ready = there ? 1 : 0;
                        lock.unlock();
                        wake();
                        continue;
                    }
                    a = std::move(asks.back());  // (the newest: those before it are out of date)
                    asks.clear();
                    busy = true;
                    for (const std::string& w : learned) known.erase(w);  // (added to the dictionary since)
                    learned.clear();
                }
                Answer out{a.doc, a.tag, {}};
                if (ready == 1)
                    for (const auto& [at, w] : a.words) {
                        if (!a.code.empty()) {
                            std::string low(w);
                            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            if (a.code.contains(low)) continue;
                        }
                        auto it = known.find(w);
                        if (it == known.end()) it = known.emplace(w, spell_ok(w) || spell_technical(w) || (english && spell_british(w))).first;
                        if (!it->second) out.wrong.emplace_back(at, static_cast<u32>(w.size()));
                    }
                {
                    std::lock_guard lock(mu);
                    answers.push_back(std::move(out));
                    busy = false;
                }
                wake();
            }
        });
    }
    ~SpellWork() {
        {
            std::lock_guard lock(mu);
            quit = true;
        }
        cv.notify_all();
    }
    static void wake() {
        post_wake(Wake::kSpell);
    }
    // The languages from now on: nothing is known, nor asked, until the
    // worker has their dictionaries. False: they are the ones it has.
    bool use(std::vector<std::string> l) {
        {
            std::lock_guard lock(mu);
            if (l == languages) return false;
            languages = std::move(l);
            ready = -1;
        }
        cv.notify_one();
        return true;
    }
    void ask(Ask a) {
        {
            std::lock_guard lock(mu);
            asks.push_back(std::move(a));
        }
        cv.notify_one();
    }
    void forget(const std::string& w) {  // (added to the dictionary: its answer asked again)
        std::lock_guard lock(mu);
        learned.push_back(w);
    }
    std::vector<std::string> learned;  // (mu)
};

struct SpellUi {
    std::string setting;                    // the languages as set, and the scripts they are in
    SpellScripts scripts = kSpellAscii;
    u64 doc = 0, rev = ~0ull, tag = 0, due_ns = 0;
    u64 key[4] = {};                        // (the view the words were asked for: top, bottom, colours)
    std::vector<std::pair<u64, u32>> wrong;  // in the document as of rev
    std::vector<GridDeco> decos;
};

// Which of a line's bytes are prose to check: in code, comments and
// strings; in Markdown, text that is not code or an address; in a file
// with no colours, all of it.
namespace {

enum Prose : u8 { kProseNone, kProseCode, kProseMarkdown, kProseAll };

// A document whose words are checked when it is in front: a file's own
// text (not a terminal's, a picture's, a preview's, ...).
// (Never what blit wrote itself: a listing, a report, in its cache.)
bool spell_checkable(const Doc& d) {
    static const std::string cache = cache_dir() + "/";
    return !d.read_only && d.has_own_text() && !d.ed.path.empty() && !d.ed.path.starts_with(cache);
}

// In code, its comments and its documentation (a docstring): prose. Not
// its strings, which are names, paths, keys and messages to a program
// (an include's <cmath>, a JSON key, a format) far more often than words.
bool prose_style(Prose kind, std::string_view name) {
    if (kind == kProseCode) return name.starts_with("comment") || name.starts_with("string.documentation") || name.starts_with("string.doc");
    return !(name.find("raw") != std::string_view::npos || name.find("url") != std::string_view::npos || name.find("link") != std::string_view::npos ||
             name.starts_with("punctuation") || name.starts_with("label"));
}

}  // namespace

void SpellFeature::work_now() {
    const std::string& setting = workspace_.config().spell_language;
    if (work_ && spell_ && spell_->setting == setting) return;
    const std::vector<std::string> languages = spell_languages(setting);
    if (!work_) work_ = std::make_shared<SpellWork>(languages);
    else work_->use(languages);
    // (What was asked before is not taken for an answer now: the count goes on.)
    const u64 tag = spell_ ? spell_->tag + 1 : 0;
    spell_ = std::make_shared<SpellUi>();
    spell_->setting = setting, spell_->scripts = spell_scripts(languages), spell_->tag = tag;
}

void SpellFeature::marks(FrameDesc& fd) {
    if (!workspace_.config().spell || frame_.front_view() >= fd.view_count || !docs_.front_doc()) return;
    Doc& d = *docs_.front_doc();
    if (!spell_checkable(d)) return;
    work_now();
    if (work_->ready == 0) return;
    SpellUi& u = *spell_;
    GridSpec& g = fd.views[frame_.front_view()].grid;
    const u64 now = now_ns();
    if (u.doc != d.id) {
        SpellUi fresh;
        fresh.setting = std::move(u.setting), fresh.scripts = u.scripts, fresh.tag = u.tag;
        u = std::move(fresh);
        u.doc = d.id;
    }
    if (u.rev != d.ed.revision()) {  // (changed: what is past the change is not known any more)
        const u64 low = u.rev == ~0ull ? 0 : d.ed.edit_log().changed_since(u.rev, d.ed.revision());
        std::erase_if(u.wrong, [&](const std::pair<u64, u32>& w) { return w.first + w.second >= low; });
        u.rev = d.ed.revision();
        u.due_ns = now + 300'000'000ull;
    }
    const u64 key[4] = {g.top_line, g.bottom(), d.hl_gen, d.ed.revision()};
    if (!std::equal(std::begin(key), std::end(key), std::begin(u.key))) {
        std::copy(std::begin(key), std::end(key), std::begin(u.key));
        u.due_ns = std::max<u64>(u.due_ns, now + 100'000'000ull);  // (once the view has been still a moment: not while it scrolls)
    }
    if (u.due_ns && now >= u.due_ns && work_->ready == 1) {
        u.due_ns = 0;
        const std::string lang = docs_.front_language();
        const Prose kind_of_file = lang == "markdown" ? kProseMarkdown : d.syntax.active() ? kProseCode : (lang.empty() || lang == "text") ? kProseAll : kProseNone;
        if (kind_of_file != kProseNone) {
            SpellWork::Ask a;
            a.doc = d.id;
            a.tag = ++u.tag;
            static const Highlights kNone;  // (not a temporary: with one, the file's highlights were copied for each request)
            const Highlights& hl = d.syntax.active() ? d.syntax.highlights() : kNone;
            const std::vector<std::string>& names = d.syntax.style_names();
            const Buffer& b = d.ed.buf;
            for (u64 l = g.top_line; l < g.bottom() && l < b.line_count(); ++l) {
                const u64 s = b.line_start(l), e = d.ed.line_end(l);
                if (e - s > 2000) continue;
                // (A note's cell is code, whatever is around it.)
                const LspCell* cell = kind_of_file == kProseMarkdown ? cell_at(docs_.doc_cells(d), static_cast<u32>(l)) : nullptr;
                const Prose kind = cell ? kProseCode : kind_of_file;
                const std::string text = b.text(s, e - s);
                // The runs of prose on the line, each looked through for words.
                size_t m = hl.empty() ? 0 : hl.upper(s);
                u8 st = m && !hl.empty() ? hl.style[m - 1] : 0;
                size_t run = std::string::npos;
                std::vector<std::pair<size_t, size_t>> runs;  // (the line's prose, [a0, a1))
                auto words = [&](size_t a0, size_t a1) {
                    runs.emplace_back(a0, a1);
                    for (const auto& [o, n] : spell_words(std::string_view(text).substr(a0, a1 - a0), u.scripts)) a.words.emplace_back(s + a0 + o, text.substr(a0 + o, n));
                };
                bool ticked = false;  // (Markdown: inside `code`, which is not prose whatever its colour)
                // (What blit reads itself: a .sql file's database, sqltext.hpp; a recipe for data, datagen.hpp.)
                const std::string_view said = str_trim_left(text);
                const bool address = kind == kProseCode && (said.starts_with("-- blit: ") || said.starts_with("// blit: ") || said.starts_with("# blit: "));
                for (size_t i = 0; i <= text.size() && !address; ++i) {
                    if (!hl.empty())
                        while (m < hl.size() && hl.at(m) <= s + i) st = hl.style[m++];
                    if (kind == kProseMarkdown && i < text.size() && text[i] == '`') ticked = !ticked;
                    const bool in = i < text.size() && !ticked && text[i] != '`' && (kind == kProseAll || (kind == kProseMarkdown && st == 0) || (st && st < names.size() && prose_style(kind, names[st])));
                    if (in && run == std::string::npos) run = i;
                    if (!in && run != std::string::npos) {
                        words(run, i);
                        run = std::string::npos;
                    }
                }
                // (The code's own names on the line, for its comments to use:
                // a comment naming vecstat, or median_of's parts, is right.)
                if (kind == kProseCode)
                    for (size_t i = 0, r = 0; i < text.size();) {
                        while (r < runs.size() && runs[r].second <= i) ++r;
                        if (r < runs.size() && runs[r].first <= i) {  // (prose: not the code's names)
                            i = runs[r].second;
                            continue;
                        }
                        if (!(std::isalpha(static_cast<unsigned char>(text[i])) || text[i] == '_')) {
                            ++i;
                            continue;
                        }
                        size_t j = i;
                        while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_')) ++j;
                        std::string name = text.substr(i, j - i);
                        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        for (size_t from = 0; from <= name.size();) {  // (and each part of a snake_case name)
                            const size_t us = std::min(name.find('_', from), name.size());
                            if (us > from) a.code.insert(name.substr(from, us - from));
                            from = us + 1;
                        }
                        a.code.insert(std::move(name));
                        i = j;
                    }
            }
            // (The project's name and the file's own.)
            for (std::string n : {workspace_.build_root().substr(workspace_.build_root().find_last_of('/') + 1), d.ed.path.substr(d.ed.path.find_last_of('/') + 1)}) {
                n = n.substr(0, n.find('.'));
                for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (!n.empty()) a.code.insert(n);
            }
            work_->ask(std::move(a));
        }
    }
    // What is known to be wrong, underlined.
    if (u.wrong.empty()) return;
    u.decos.assign(g.decos.begin(), g.decos.end());
    const Buffer& b = d.ed.buf;
    for (const auto& [at, n] : u.wrong) {
        if (at + n > b.size()) continue;
        const u64 l = b.line_of(at);
        if (l < g.top_line || l >= g.bottom()) continue;
        const u64 s = b.line_start(l);
        u.decos.push_back({l, d.ed.col_between(s, at), d.ed.col_between(s, at + n), 3});
    }
    g.decos = u.decos;
}

// The worker has answered: the newest answer for the file in front is what is wrong.
void SpellFeature::take() {
    if (!work_) return;
    std::vector<SpellWork::Answer> got;
    {
        std::lock_guard lock(work_->mu);
        got.swap(work_->answers);
    }
    if (spell_)
        for (SpellWork::Answer& a : got)
            if (a.doc == spell_->doc && a.tag == spell_->tag) spell_->wrong = std::move(a.wrong);
    status_.redraw();
}

// When the words on show are next asked about: -1 while nothing is due,
// or what is due cannot be asked yet (the file it was for is not in front,
// a terminal is, the checker is not known to be there: each wakes the main
// loop itself when it changes). Due with nothing to ask, the loop would be
// woken at once every turn, for good.
int SpellFeature::wait_ms() const {
    if (!spell_ || !spell_->due_ns || !workspace_.config().spell || !work_ || work_->ready != 1) return -1;
    if (!docs_.front_doc() || !panels_.tab_in_front(spell_->doc) || !spell_checkable(*docs_.front_doc())) return -1;
    const u64 now = now_ns();
    return spell_->due_ns <= now ? 0 : static_cast<int>((spell_->due_ns - now) / 1'000'000 + 1);
}

// Option+Enter on a word underlined as wrong: what it might be, or it
// added to the dictionary. False: the cursor is not on one.
// Why spelling is not checked here, once the checker has been looked for
// ("" while it is not known, or it is there); the worker started if not yet.
std::string SpellFeature::not_checked() {
    if (!workspace_.config().spell) return {};
    work_now();
    return work_->ready == 0 ? spell_missing() : std::string();
}

// (Languages without a dictionary, where others have one, too.)
std::string SpellFeature::missing() {
    if (!workspace_.config().spell) return {};
    work_now();
    return work_->ready == -1 ? std::string() : spell_missing();
}

bool SpellFeature::fix() {
    // Asked for on a word where nothing checks spelling: why, said (and
    // the language server's actions, if any, still offered).
    if (const std::string why = not_checked(); !why.empty()) {
        const Editor& ed = docs_.front_doc()->ed;
        const u64 cur = ed.cursor();
        char c[2] = {};
        ed.buf.read(cur > 0 ? cur - 1 : 0, c, cur > 0 ? 2 : 1);
        const bool word = std::isalpha(static_cast<u8>(c[0])) || std::isalpha(static_cast<u8>(c[1]));
        if (word) status_.notify("Spelling is not checked: " + why + " (editor.spell_check in Settings)", 1);
        return false;
    }
    if (!spell_ || spell_->doc != docs_.front_doc()->id || spell_->rev != docs_.front_doc()->ed.revision()) return false;
    Editor& ed = docs_.front_doc()->ed;
    const u64 cur = ed.cursor();
    for (const auto& [at, n] : spell_->wrong) {
        if (cur < at || cur > at + n) continue;
        const std::string word = ed.buf.text(at, n);
        std::vector<std::string> guesses = spell_suggest(word);
        std::vector<std::string> rows = guesses;
        rows.push_back("Add \xE2\x80\x9C" + word + "\xE2\x80\x9D to the dictionary");
        const u64 doc = docs_.front_doc()->id, rev = ed.revision();
        frame_.popups_close();
        status_.choose("Spelling of \xE2\x80\x9C" + word + "\xE2\x80\x9D", std::move(rows), [this, guesses, word, at, n, doc, rev](int i) {
            if (i < 0 || !panels_.tab_in_front(doc) || docs_.front_doc()->ed.revision() != rev) return;
            if (static_cast<size_t>(i) < guesses.size()) {
                if (docs_.vendor_refuse(*docs_.front_doc())) return;
                if (workspace_.config().modal) docs_.vim_attach();
                docs_.front_doc()->ed.replace(at, at + n, guesses[static_cast<size_t>(i)]);
            } else {
                spell_learn(word);
                if (work_) work_->forget(word);
                std::erase_if(spell_->wrong, [&](const std::pair<u64, u32>& w) { return docs_.front_doc()->ed.buf.text(w.first, w.second) == word; });
            }
            spell_->due_ns = now_ns();
            status_.redraw();
        });
        return true;
    }
    return false;
}

// For the tests: the words underlined as wrong in the split in front
// (once the checker has looked), or why there are none.
std::string SpellFeature::dump() {
    if (!workspace_.config().spell) return "off";
    // (The words on show asked about as a frame is drawn, and checked: until
    // the checker has nothing left and nothing is due.)
    frame_.frame_now();
    tasks_.settle_until(
        [&] {
            bool idle = work_ && work_->ready != -1;
            if (idle && work_) {
                std::lock_guard lock(work_->mu);
                idle = work_->asks.empty() && !work_->busy;
            }
            // (No checker: what is due stays due, as nothing will look at it.)
            return idle && spell_ && (!spell_->due_ns || work_->ready == 0) && !frame_.redraw_due();
        },
        5'000);
    take();
    if (!work_ || work_->ready != 1) return "no checker";
    std::string out;
    for (const auto& [at, n] : spell_ ? spell_->wrong : std::vector<std::pair<u64, u32>>{}) out += (out.empty() ? "" : " ") + docs_.front_doc()->ed.buf.text(at, n);
    return out.empty() ? "none" : out;
}

}  // namespace blit
