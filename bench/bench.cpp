// Headless benchmarks for the text core: no window, no GPU.
//   blit_bench gen DIR          write the test corpus
//   blit_bench run FILE [name]  run the benchmarks on FILE, one JSON line each
//   blit_bench notes DIR [N]    make N notes (10,000) in DIR, index them, change some and search them
#include <sys/resource.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <future>
#include <mutex>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "crashscan.hpp"
#include "editor.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grid.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "notelinks.hpp"
#include "noteshere.hpp"
#include "notesdb.hpp"
#include "notesindex.hpp"
#include "notequeryrun.hpp"
#include "scan.hpp"
#include "syntax.hpp"
#if !defined(_WIN32)
#include "term.hpp"
#endif
#include "vim.hpp"

using namespace blit;

namespace {

u64 rng_state = 0x243F6A8885A308D3ull;
u64 rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

double rss_mb() {
    rusage ru;
    getrusage(RUSAGE_SELF, &ru);
#if defined(__APPLE__)
    return static_cast<double>(ru.ru_maxrss) / (1024.0 * 1024.0);
#else
    return static_cast<double>(ru.ru_maxrss) / 1024.0;
#endif
}

volatile u64 sink;

// Runs `op` in batches until enough time has passed; reports ns per op.
template <class Op>
double per_op(u64 min_ops, Op&& op) {
    u64 done = 0;
    const u64 t0 = now_ns();
    u64 t1 = t0;
    while (done < min_ops || t1 - t0 < 200'000'000) {
        for (int i = 0; i < 256; ++i) op();
        done += 256;
        t1 = now_ns();
    }
    return static_cast<double>(t1 - t0) / static_cast<double>(done);
}

void emit(const char* file, const char* name, const char* unit, double value) {
    const char* base = std::strrchr(file, '/');
    std::printf("{\"file\":\"%s\",\"bench\":\"%s\",\"unit\":\"%s\",\"value\":%.3f}\n", base ? base + 1 : file, name, unit,
                value);
    std::fflush(stdout);
}

// ---------------------------------------------------------------- corpus

void write_file(const std::string& path, const std::string& unit, size_t bytes) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::perror(path.c_str());
        std::exit(1);
    }
    size_t done = 0;
    while (done < bytes) {
        size_t n = std::min(unit.size(), bytes - done);
        std::fwrite(unit.data(), 1, n, f);
        done += n;
    }
    std::fclose(f);
    std::printf("wrote %s (%zu MB)\n", path.c_str(), bytes >> 20);
}

int gen(const char* dir) {
    std::string d = dir;
    // Source-code-like text: short indented lines.
    std::string code;
    static const char* const lines[] = {
        "static int handle_request(struct conn *c, const struct request *req)\n",
        "{\n",
        "    struct response rsp = {0};\n",
        "    if (!req || req->len == 0) {\n",
        "        log_warn(\"empty request from %s\", c->peer);\n",
        "        return -EINVAL;\n",
        "    }\n",
        "\n",
        "    for (size_t i = 0; i < req->nheaders; i++) {\n",
        "        const struct header *h = &req->headers[i];\n",
        "        if (strcasecmp(h->name, \"content-length\") == 0)\n",
        "            rsp.body_len = strtoull(h->value, NULL, 10);\n",
        "    }\n",
        "\t/* tabs appear too */\n",
        "    return send_response(c, &rsp);\n",
        "}\n",
        "\n",
    };
    while (code.size() < (1u << 20))
        for (const char* l : lines) code += l;
    write_file(d + "/code-1m.txt", code, 1u << 20);
    write_file(d + "/code-100m.txt", code, 100u << 20);

    // Log-like text: ~120 column lines.
    std::string log;
    for (int i = 0; log.size() < (4u << 20); ++i) {
        char buf[256];
        std::snprintf(buf, sizeof buf,
                      "2026-11-14T10:%02d:%02d.%03dZ INFO  [worker-%02d] request id=%08x path=/api/v2/items/%d "
                      "status=200 bytes=%d dur=%dms\n",
                      i / 60 % 60, i % 60, i * 7 % 1000, i % 32, i * 2654435761u, i % 9973, 512 + i % 4096, i % 250);
        log += buf;
    }
    write_file(d + "/log-1g.txt", log, 1u << 30);

    // One enormous line.
    std::string json = "{\"id\":123456,\"name\":\"item\",\"tags\":[\"a\",\"b\",\"c\"],\"value\":3.14159},";
    write_file(d + "/longline-64m.txt", json, 64u << 20);

    // Mixed scripts.
    std::string utf;
    static const char* const ulines[] = {
        "English text mixed with café, naïve, and Ünïcödé.\n",
        "日本語のテキスト：これはテストです。漢字とかなが混ざっています。\n",
        "Русский текст: быстрая коричневая лиса прыгает через ленивую собаку.\n",
        "中文文本：敏捷的棕色狐狸跳过了懒狗。\n",
        "Ελληνικά: γρήγορη καφέ αλεπού. 한국어: 빠른 갈색 여우.\n",
        "math: ∀x ∈ ℝ, x² ≥ 0 ⇒ √(x²) = |x|; arrows → ← ↑ ↓\n",
    };
    while (utf.size() < (1u << 20))
        for (const char* l : ulines) utf += l;
    write_file(d + "/utf8-16m.txt", utf, 16u << 20);
    return 0;
}

// ---------------------------------------------------------------- benchmarks

int run(const char* file, const char* only) {
    auto want = [&](const char* name) { return !only || !std::strcmp(only, name); };

    // Load: best of several, each from scratch (page cache warm).
    double best_ms = 1e30;
    u64 size = 0, lines = 0;
    for (int i = 0; i < 7; ++i) {
        Editor e;
        std::string err;
        const u64 t0 = now_ns();
        if (!e.open(file, &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        best_ms = std::min(best_ms, static_cast<double>(now_ns() - t0) * 1e-6);
        size = e.buf.size();
        lines = e.buf.line_count();
    }
    if (want("load")) {
        emit(file, "load_ms", "ms", best_ms);
        emit(file, "load_gb_per_s", "GB/s", static_cast<double>(size) / (1u << 30) / (best_ms * 1e-3));
    }

    Editor ed;
    std::string err;
    ed.open(file, &err);
    Buffer& b = ed.buf;
    if (want("load")) {
        emit(file, "rss_after_load_mb", "MB", rss_mb());
        emit(file, "index_mb", "MB", static_cast<double>(b.index_bytes()) / (1u << 20));
    }

    if (want("line_start"))
        emit(file, "line_start_random_ns", "ns", per_op(200000, [&] { sink = b.line_start(rnd() % lines); }));
    if (want("line_of"))
        emit(file, "line_of_random_ns", "ns", per_op(200000, [&] { sink = b.line_of(rnd() % (size + 1)); }));

    if (want("read")) {
        // Full pass over the text through the reader, touching every byte.
        const u64 t0 = now_ns();
        u64 total = 0, sum = 0;
        for (int rep = 0; rep < 3; ++rep) {
            Buffer::Reader r = b.reader(0);
            for (std::string_view c = r.chunk(); !c.empty(); c = r.chunk()) {
                sum += count_nl(c.data(), c.size());
                total += c.size();
                r.advance(static_cast<u32>(c.size()));
            }
        }
        sink = sum;
        emit(file, "scan_all_gb_per_s", "GB/s",
             static_cast<double>(total) / (1u << 30) / (static_cast<double>(now_ns() - t0) * 1e-9));
    }

    // Grid fill: what one frame costs on the CPU, for a 4K-ish window.
    if (want("fill")) {
        // BLIT_BENCH_FONT picks the font; BLIT_BENCH_LIGATURES=1 turns the
        // ligature pass on, to measure what it costs.
        FontSpec spec;
        if (const char* f = std::getenv("BLIT_BENCH_FONT")) spec.family = f;
        spec.ligatures = std::getenv("BLIT_BENCH_LIGATURES") != nullptr;
        Font font;
        if (!font.init(spec, &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        if (spec.ligatures && !font.ligatures()) std::fprintf(stderr, "note: this font has no ligatures\n");
        const std::string tag = spec.ligatures ? "_ligatures" : "";
        auto emit_fill = [&](const char* name, double us) { emit(file, (std::string(name) + tag).c_str(), "us", us); };
        GridSpec g;
        g.cols = 290;
        g.rows = 82;
        std::vector<u32> cells(static_cast<size_t>(g.cols) * g.rows);
        emit_fill("fill_frame_sequential_us", 1e-3 * per_op(2000, [&] {
                 g.top_line = (g.top_line + 3) % lines;
                 fill_grid(b, font, g, cells.data());
             }));
        emit_fill("fill_frame_random_us", 1e-3 * per_op(2000, [&] {
                 g.top_line = rnd() % lines;
                 fill_grid(b, font, g, cells.data());
             }));
        g.top_line = lines / 2;
        g.has_sel = true;
        g.sel_line0 = 0;
        g.sel_line1 = lines;
        emit_fill("fill_frame_selected_us", 1e-3 * per_op(2000, [&] {
                 g.top_line = (g.top_line + 3) % lines;
                 fill_grid(b, font, g, cells.data());
             }));
        g.has_sel = false;
        g.top_line = 0;
        emit_fill("fill_frame_hscroll_us", 1e-3 * per_op(2000, [&] {
                 g.first_col = (g.first_col + 7) % 4000;
                 fill_grid(b, font, g, cells.data());
             }));
        // With indent lines: every frame at a new place (each row's
        // indentation is read off the cells afresh), and the same rows
        // again (it is remembered).
        g.first_col = 0;
        g.guide_step = 4;
        g.guide_inks = 6;
        GuideCache guides;
        emit_fill("fill_frame_guides_us", 1e-3 * per_op(2000, [&] {
                 g.top_line = (g.top_line + 3) % lines;
                 fill_grid(b, font, g, cells.data());
                 guide_grid(b, g, cells.data(), guides);
             }));
        emit_fill("fill_frame_guides_same_rows_us", 1e-3 * per_op(2000, [&] {
                 fill_grid(b, font, g, cells.data());
                 guide_grid(b, g, cells.data(), guides);
             }));
        // Scrolled a column sideways, the cells no longer show where each
        // line starts, and its indentation is read from the text instead.
        g.first_col = 1;
        emit_fill("fill_frame_guides_from_text_us", 1e-3 * per_op(2000, [&] {
                 g.top_line = (g.top_line + 3) % lines;
                 fill_grid(b, font, g, cells.data());
                 guide_grid(b, g, cells.data(), guides);
             }));
        g.guide_step = 0;
        emit_fill("fill_frame_one_column_in_us", 1e-3 * per_op(2000, [&] {
                 g.top_line = (g.top_line + 3) % lines;
                 fill_grid(b, font, g, cells.data());
             }));
        sink = cells[0];
    }

    // Git's part that is blit's own work: a number per line of the text, and
    // the comparison of two such lists (the text against its committed
    // version) that gives the marks beside changed lines. Both run on git's
    // thread, not the editor's.
    if (want("git")) {
        std::vector<Piece> pieces;
        b.snapshot(&pieces);
        const u64 t0 = now_ns();
        const std::vector<u64> base = line_hashes(std::span<const Piece>(pieces));
        const double hash_ms = static_cast<double>(now_ns() - t0) * 1e-6;
        emit(file, "git_line_hashes_ms", "ms", hash_ms);
        emit(file, "git_line_hashes_gb_per_s", "GB/s", static_cast<double>(size) / (1u << 30) / (hash_ms * 1e-3));
        // Twenty changes spread through the file: lines altered, a few taken out, a few put in.
        std::vector<u64> now = base;
        const size_t stride = std::max<size_t>(1, now.size() / 21);
        for (size_t k = 1; k <= 20 && k * stride < now.size(); ++k) {
            const auto at = now.begin() + static_cast<std::ptrdiff_t>(k * stride);
            if (k % 3 == 0) now.erase(at);
            else if (k % 3 == 1) now.insert(at, 3, 0x1234567 + k);
            else *at ^= 1;
        }
        size_t hunks = 0;
        emit(file, "git_diff_20_changes_us", "us", 1e-3 * per_op(base.size() > 1000000 ? 3 : 50, [&] { hunks = diff_lines(base, now).size(); }));
        emit(file, "git_diff_hunks", "count", static_cast<double>(hunks));
        emit(file, "git_diff_unchanged_us", "us", 1e-3 * per_op(base.size() > 1000000 ? 3 : 50, [&] { sink = diff_lines(base, base).size(); }));
    }

    // What the view asks of a whole text: its widest line, which limits
    // sideways scrolling (measured when the view is first scrolled sideways,
    // on a thread of its own for a big file), and its indentation step.
    if (want("view")) {
        std::vector<Piece> pieces;
        b.snapshot(&pieces);
        u64 cols = 0;
        const u64 t0 = now_ns();
        cols = Editor::widest_columns(pieces, 4);
        const double ms = static_cast<double>(now_ns() - t0) * 1e-6;
        emit(file, "widest_line_ms", "ms", ms);
        emit(file, "widest_line_gb_per_s", "GB/s", static_cast<double>(size) / (1u << 30) / (ms * 1e-3));
        emit(file, "widest_line_columns", "count", static_cast<double>(cols));
        emit(file, "guess_indent_us", "us", 1e-3 * per_op(200, [&] { sink = ed.guess_indent(); }));
    }

    // Finding files and text (finder.cpp). All of it runs on the finder's
    // own threads; these are the pieces, one thread each, so the numbers say
    // what a search costs, not how many cores there are.
#if !defined(_WIN32)
    // What a terminal's reading thread does with a program's output: the
    // screen (200 by 50, fed 64 KB at a time), and for a build's output the
    // problems read from it as well (buildscan.cpp); on this file, and on a
    // build's output made up here (32 MB: Ninja's progress written over
    // itself, GCC's coloured errors and warnings with their source lines,
    // make going into folders, CMake's and Python's).
    if (want("term")) {
        std::string text;
        if (FILE* f = std::fopen(file, "rb")) {
            char buf[1 << 16];
            size_t k;
            while ((k = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, k);
            std::fclose(f);
        }
        std::string log;
        for (u32 i = 0; log.size() < (32u << 20); ++i) {
            const std::string n = std::to_string(i), dir = "src/module" + std::to_string(i % 41);
            log += "\r[" + n + "/90000] Building CXX object CMakeFiles/app.dir/" + dir + "/file" + n + ".cpp.o\x1b[K";
            if (i % 7 == 0) {
                log += "\r\nFAILED: CMakeFiles/app.dir/" + dir + "/file" + n + ".cpp.o\r\n/usr/bin/c++ -O2 -std=c++23 -Iinclude -c ../" + dir + "/file" + n + ".cpp\r\n";
                log += "\x1b[01m\x1b[K../" + dir + "/file" + n + ".cpp:" + std::to_string(i % 900 + 1) + ":17:\x1b[m\x1b[K \x1b[01;31m\x1b[Kerror: \x1b[m\x1b[K'\x1b[01m\x1b[Kvalue" + n +
                       "\x1b[m\x1b[K' was not declared in this scope\r\n";
                log += "  " + std::to_string(i % 900 + 1) + " |     return value" + n + " + 1;\r\n      |            \x1b[01;31m\x1b[K^~~~~~\x1b[m\x1b[K\r\n";
                log += "../include/common.hpp:" + std::to_string(i % 50 + 1) + ":5: warning: unused variable 'x' [-Wunused-variable]\r\n";
            }
            if (i % 101 == 0) log += "make[2]: Entering directory '/home/me/project/" + dir + "'\r\n";
            if (i % 997 == 0) log += "CMake Warning at cmake/deps.cmake:12 (message):\r\n  Dependency " + n + " not found\r\n\r\n";
            if (i % 499 == 0) log += "Traceback (most recent call last):\r\n  File \"/home/me/project/tools/gen.py\", line 40, in <module>\r\n    main()\r\nKeyError: '" + n + "'\r\n";
        }
        // (crash: the crash scan as well, as the terminal's reader runs it
        // on a task's output: before the screen, its lines put in between.)
        auto rate = [&](const std::string& in, bool screen, bool problems, size_t* found, bool crash = false) {
            double best = 1e30;
            for (int run = 0; run < 3; ++run) {
                Term t(200, 50);
                BuildScan scan("/home/me/project/build");  // (no file looked for: as on another machine)
                CrashScan crashes(CrashOptions{"/home/me/project", {}, {}, false});
                std::vector<CrashScan::Insert> decoded;
                size_t count = 0;
                const u64 t0 = now_ns();
                for (size_t at = 0; at < in.size(); at += 65536) {
                    const std::string_view piece = std::string_view(in).substr(at, 65536);
                    if (crash) {
                        decoded.clear();
                        crashes.feed(piece, &decoded);
                        size_t from = 0;
                        for (const CrashScan::Insert& l : decoded) {
                            if (screen) t.feed(piece.substr(from, l.at - from)), t.feed(l.text);
                            from = l.at;
                        }
                        if (screen) t.feed(piece.substr(from));
                    } else if (screen) {
                        t.feed(piece);
                    }
                    if (problems) {
                        scan.feed(piece);
                        count += scan.found().size();
                        scan.found().clear();
                    }
                }
                best = std::min(best, static_cast<double>(now_ns() - t0) * 1e-9);
                if (found) *found = count;
            }
            return static_cast<double>(in.size()) / (1u << 20) / best;
        };
        size_t found = 0;
        emit(file, "term_feed_mb_per_s", "MB/s", rate(text, true, false, nullptr));
        emit(file, "term_feed_scan_mb_per_s", "MB/s", rate(text, true, true, nullptr));
        emit(file, "build_scan_mb_per_s", "MB/s", rate(text, false, true, nullptr));
        emit("build-log-32m", "term_feed_mb_per_s", "MB/s", rate(log, true, false, nullptr));
        emit("build-log-32m", "term_feed_scan_mb_per_s", "MB/s", rate(log, true, true, nullptr));
        emit("build-log-32m", "build_scan_mb_per_s", "MB/s", rate(log, false, true, &found));
        emit("build-log-32m", "build_scan_problems", "count", static_cast<double>(found));
        emit(file, "term_feed_scan_crash_mb_per_s", "MB/s", rate(text, true, true, nullptr, true));
        emit(file, "crash_scan_mb_per_s", "MB/s", rate(text, false, false, nullptr, true));
        emit("build-log-32m", "term_feed_scan_crash_mb_per_s", "MB/s", rate(log, true, true, nullptr, true));
        emit("build-log-32m", "crash_scan_mb_per_s", "MB/s", rate(log, false, false, nullptr, true));
    }
#endif

    if (want("find")) {
        // Names: 200,000 paths of the usual shape, ranked against what might be typed.
        FileIndex ix;
        static const char* const dirs[] = {"src", "lib", "include", "tests", "tools", "docs", "third_party", "cmd"};
        static const char* const parts[] = {"widget", "cache", "render", "buffer", "parser", "index", "socket", "layout", "shader", "editor", "config", "stream"};
        static const char* const ends[] = {".cpp", ".hpp", ".c", ".h", ".py", ".rs", ".md", ".txt"};
        for (u32 i = 0; i < 200000; ++i) {
            ix.offs.push_back(static_cast<u32>(ix.names.size()));
            ix.names += std::string(dirs[i % 8]) + "/module" + std::to_string(i % 97) + "/" + parts[(i / 8) % 12] + "_" + parts[(i / 96) % 12] + "_" + std::to_string(i % 1000) +
                        ends[(i / 7) % 8];
        }
        ix.offs.push_back(static_cast<u32>(ix.names.size()));
        emit(file, "find_names_paths", "count", static_cast<double>(ix.size()));
        emit(file, "find_names_bytes", "bytes", static_cast<double>(ix.names.size()));
        struct Query {
            const char* typed;
            const char* name;
        };
        for (const Query q : {Query{"wc", "find_names_2_letters_ms"}, Query{"widcach", "find_names_7_letters_ms"}, Query{"src render 42 cpp", "find_names_4_words_ms"},
                              Query{"zqzqzq", "find_names_no_match_ms"}}) {
            const std::vector<FuzzyTerm> terms = fuzzy_terms(q.typed);
            FindResults r;
            emit(file, q.name, "ms", 1e-6 * per_op(5, [&] { Finder::rank_names(ix, terms, &r); }));
            emit(file, (std::string(q.name) + "_matched").c_str(), "count", static_cast<double>(r.matched));
        }
        // Text: this file's own text (the first 256 MB of it), searched for
        // words that are not there (how fast it is passed over: one with a
        // rare letter in it, one of common letters, one with a capital), and
        // for one that is on many lines (what a line found costs).
        const u64 take = std::min<u64>(size, 256u << 20);
        const std::string text = b.text(0, take);
        std::vector<FindHit> hits;
        auto pass = [&](const char* typed, const char* name) {
            const std::vector<FuzzyTerm> terms = fuzzy_terms(typed);
            hits.clear();
            const u64 t0 = now_ns();
            Finder::grep(text, terms, 0, 1u << 30, &hits);
            const double ms = static_cast<double>(now_ns() - t0) * 1e-6;
            emit(file, (std::string(name) + "_gb_per_s").c_str(), "GB/s", static_cast<double>(take) / (1u << 30) / (ms * 1e-3));
            return ms;
        };
        pass("qzjxvkqzjx", "find_text_absent_rare_letters");
        pass("tensor", "find_text_absent_common_letters");
        pass("Tensor", "find_text_absent_exact_case");
        pass("tensor shape", "find_text_absent_two_words");
        const double common_ms = pass("return", "find_text_common_word");
        emit(file, "find_text_common_word_lines", "count", static_cast<double>(hits.size()));
        emit(file, "find_text_common_word_ns_per_line", "ns", hits.empty() ? 0.0 : common_ms * 1e6 / static_cast<double>(hits.size()));

        // The same text searched in files with regular expressions on
        // (Finder::grep's pattern mode, regex.hpp), and a phrase as it
        // stands (what replacing searches for): a pattern with a piece of
        // plain text in it, a class with none, an alternation, one with no
        // plain text that is on many lines.
        auto pattern = [&](const char* typed, bool regex, const char* name) {
            hits.clear();
            const u64 t0 = now_ns();
            grep_pattern(text, typed, TextQuery{regex, !regex, false}, 0, 1u << 30, &hits);
            const double ms = static_cast<double>(now_ns() - t0) * 1e-6;
            emit(file, (std::string(name) + "_gb_per_s").c_str(), "GB/s", static_cast<double>(take) / (1u << 30) / (ms * 1e-3));
            return ms;
        };
        pattern("tensor shape", false, "find_text_phrase_absent");
        pattern("qzjx\\d\\+", true, "find_text_regex_absent_with_text");
        pattern("[A-Z]\\{3}[0-9]\\{4}", true, "find_text_regex_absent_class");
        pattern("qzjx\\|vkqz\\|zzqq", true, "find_text_regex_absent_alternation");
        const double many_ms = pattern("\\<\\d\\+\\>", true, "find_text_regex_numbers");
        emit(file, "find_text_regex_numbers_lines", "count", static_cast<double>(hits.size()));
        emit(file, "find_text_regex_numbers_ns_per_line", "ns", hits.empty() ? 0.0 : many_ms * 1e6 / static_cast<double>(hits.size()));
        // And with a back-reference (the backtracker): a word said twice,
        // which no plain text narrows down, so every line goes through it.
        pattern("\\<\\(\\w\\+\\)\\s\\+\\1\\>", true, "find_text_regex_backref_doubled_word");
        emit(file, "find_text_regex_backref_doubled_word_lines", "count", static_cast<double>(hits.size()));

        // Vim's / in the document itself (Vim::find, where the pieces lie,
        // on as many threads as it takes past the first 8 MB): a word that
        // is not there, from the top to the end; and the same patterns as
        // regular expressions, each match after the last counted on one
        // thread (as :s and the highlighting go through them).
        auto in_doc = [&](const char* typed, const char* name) {
            const Vim::Pattern p = Vim::parse_pattern(typed);
            const u64 t0 = now_ns();
            sink = Vim::find(b, p, ~0ull, true, false);
            const double ms = static_cast<double>(now_ns() - t0) * 1e-6;
            emit(file, (std::string(name) + "_ms").c_str(), "ms", ms);
        };
        in_doc("qzjxvkqzjx", "find_vim_absent_rare_letters");
        in_doc("tensor", "find_vim_absent_common_letters");
        in_doc("tensor\\c", "find_vim_absent_any_case");
        in_doc("qzjx\\d\\+", "find_vim_regex_absent_with_text");
        in_doc("[A-Z]\\{3}[0-9]\\{4}", "find_vim_regex_absent_class");
        in_doc("qzjx\\|vkqz\\|zzqq", "find_vim_regex_absent_alternation");
        auto every = [&](const char* typed, const char* name) {
            const Vim::Pattern p = Vim::parse_pattern(typed);
            u64 n = 0;
            const u64 t0 = now_ns();
            Vim::each_whole(b, p, 0, b.size() + 1, false, [&](const RegexMatch&) { return ++n < (1u << 30); });
            const double ms = static_cast<double>(now_ns() - t0) * 1e-6;
            emit(file, (std::string(name) + "_gb_per_s").c_str(), "GB/s", static_cast<double>(size) / (1u << 30) / (ms * 1e-3));
            emit(file, (std::string(name) + "_matches").c_str(), "count", static_cast<double>(n));
        };
        every("return", "find_vim_all_word");
        every("\\<\\d\\+\\>", "find_vim_all_regex_numbers");
        every("[A-Z]\\{3}[0-9]\\{4}", "find_vim_all_regex_class");
        // On the backtracker: a word said twice (every line through it), one
        // narrowed down by its plain text, and look-behind.
        every("\\<\\(\\w\\+\\)\\s\\+\\1\\>", "find_vim_all_regex_backref_doubled_word");
        every("\\(\\w\\+\\) = \\1", "find_vim_all_regex_backref_with_text");
        every("\\(return \\)\\@<=\\w\\+", "find_vim_all_regex_lookbehind");
    }

    // Syntax highlighting: what the worker thread spends, how long colours
    // take to follow an edit, and what highlighting adds on the main thread.
    if (want("syntax")) {
        const std::string lang = Syntax::language_for(file, "");
        SyntaxOptions so;
        if (const char* m = std::getenv("BLIT_BENCH_MARGIN")) so.margin_lines = static_cast<u32>(std::atoi(m));
        Editor e;
        e.open(file, &err);
        Syntax syn;
        const u64 mid = e.buf.line_count() / 2;
        const u64 t0 = now_ns();
        if (syn.attach(e.buf, lang, so)) {
            e.listen(&syn);
            syn.want(e.buf, mid, mid + 80);
            syn.wait_idle();
            syn.poll();
            const double first_ms = static_cast<double>(now_ns() - t0) * 1e-6;
            SyntaxStats st = syn.stats();
            emit(file, "syntax_setup_ms", "ms", st.setup_ms);
            emit(file, "syntax_first_parse_ms", "ms", st.parse_ms);
            emit(file, "syntax_first_parse_mb_per_s", "MB/s", static_cast<double>(size) / (1u << 20) / (st.parse_ms * 1e-3));
            emit(file, "syntax_window_query_ms", "ms", st.query_ms);
            emit(file, "syntax_window_marks", "count", static_cast<double>(st.marks));
            emit(file, "syntax_open_to_colours_ms", "ms", first_ms);

            // Typing in the middle of the file, one character at a time.
            static const char text[] = "int value = compute(x, y) + 1; // note\n";
            e.move_to(e.buf.line_start(mid + 40), false);
            double main_ns = 0, parse_ms = 0, query_ms = 0, worst_ms = 0, turn_ms = 0, vis_ms = 0;
            const int edits = 200;
            for (int i = 0; i < edits; ++i) {
                const u64 a = now_ns();
                e.insert(std::string_view(&text[static_cast<size_t>(i) % (sizeof text - 1)], 1));
                syn.want(e.buf, mid, mid + 80);
                const u64 sent = now_ns();
                syn.wait_idle();
                const u64 c = now_ns();
                syn.poll();
                st = syn.stats();
                main_ns += static_cast<double>(sent - a);
                parse_ms += st.parse_ms;
                query_ms += st.query_ms;
                vis_ms += st.parse_ms + st.visible_ms;
                const double turn = static_cast<double>(c - a) * 1e-6;
                turn_ms += turn;
                worst_ms = std::max(worst_ms, turn);
            }
            emit(file, "syntax_key_main_thread_us", "us", main_ns * 1e-3 / edits);
            emit(file, "syntax_key_reparse_ms", "ms", parse_ms / edits);
            emit(file, "syntax_key_requery_ms", "ms", query_ms / edits);
            emit(file, "syntax_key_to_visible_colours_ms", "ms", vis_ms / edits);
            emit(file, "syntax_key_to_all_colours_ms", "ms", turn_ms / edits);
            emit(file, "syntax_key_to_all_colours_worst_ms", "ms", worst_ms);

            // The main thread's side while the worker is busy: an edit plus
            // the hand-off, without waiting for the result.
            emit(file, "syntax_key_main_thread_burst_us", "us", 1e-3 * per_op(2000, [&] {
                     e.insert("x");
                     syn.want(e.buf, mid, mid + 80);
                     syn.poll();
                 }));
            syn.wait_idle();
            syn.poll();

            // Filling the grid with colours, against the same rows without.
            // BLIT_BENCH_FONT and BLIT_BENCH_LIGATURES work as for "fill".
            Font font;
            FontSpec spec;
            if (const char* f = std::getenv("BLIT_BENCH_FONT")) spec.family = f;
            spec.ligatures = std::getenv("BLIT_BENCH_LIGATURES") != nullptr;
            if (!font.init(spec, &err)) return 1;
            u32 lut[256];
            for (u32 i = 0; i < 256; ++i) lut[i] = (i % 31 + 1) << kCellInkShift;
            GridSpec g;
            g.cols = 290;
            g.rows = 82;
            std::vector<u32> cells(static_cast<size_t>(g.cols) * g.rows);
            const u64 span = so.margin_lines > 100 ? so.margin_lines - 100 : 1;
            g.top_line = mid;
            emit(file, "fill_frame_plain_same_rows_us", "us", 1e-3 * per_op(2000, [&] {
                     g.top_line = mid + (g.top_line - mid + 3) % span;
                     fill_grid(e.buf, font, g, cells.data());
                 }));
            g.highlights = &syn.highlights();
            g.style_bits = lut;
            g.top_line = mid;
            emit(file, "fill_frame_highlighted_us", "us", 1e-3 * per_op(2000, [&] {
                     g.top_line = mid + (g.top_line - mid + 3) % span;
                     fill_grid(e.buf, font, g, cells.data());
                 }));
            // The same with italic and bold in play: every style id also
            // picks one of the four font styles.
            bool styled = true;
            for (u32 fs = 1; fs < Font::kStyles; ++fs) styled = font.ensure_style(fs) && styled;
            if (styled) {
                for (u32 i = 0; i < 256; ++i) lut[i] |= (i % Font::kStyles) << Font::kStyleShift;
                g.top_line = mid;
                emit(file, "fill_frame_styled_us", "us", 1e-3 * per_op(2000, [&] {
                         g.top_line = mid + (g.top_line - mid + 3) % span;
                         fill_grid(e.buf, font, g, cells.data());
                     }));
            }
            sink = cells[0];
            e.unlisten(&syn);
            syn.detach();
        } else if (only) {
            std::fprintf(stderr, "no grammar for this file\n");
        }
    }

    // Edits. Each starts from a fresh load so results do not depend on order.
    if (want("type")) {
        Editor e;
        e.open(file, &err);
        e.move_to(e.buf.line_start(e.buf.line_count() / 2), false);
        u64 i = 0;
        static const char text[] = "the quick brown fox jumps over the lazy dog\n";
        emit(file, "type_char_ns", "ns",
             per_op(500000, [&] { e.insert(std::string_view(&text[i++ % (sizeof text - 1)], 1)); }));
    }
    if (want("type_raw")) {
        Buffer raw;
        raw.load_file(file, &err);
        u64 off = raw.line_start(raw.line_count() / 2), i = 0;
        static const char text[] = "the quick brown fox jumps over the lazy dog\n";
        emit(file, "buffer_insert_at_cursor_ns", "ns",
             per_op(500000, [&] { raw.insert(off++, std::string_view(&text[i++ % (sizeof text - 1)], 1)); }));
    }
    if (want("random_insert")) {
        Buffer raw;
        raw.load_file(file, &err);
        emit(file, "buffer_insert_random_ns", "ns",
             per_op(200000, [&] { raw.insert(rnd() % (raw.size() + 1), "x"); }));
        emit(file, "pieces_after_random_insert", "count", static_cast<double>(raw.piece_count()));
    }
    if (want("random_erase")) {
        Buffer raw;
        raw.load_file(file, &err);
        emit(file, "buffer_erase_random_ns", "ns",
             per_op(200000, [&] { raw.erase(rnd() % raw.size(), 1 + rnd() % 8); }));
    }
    if (want("backspace")) {
        Editor e;
        e.open(file, &err);
        e.move_to(e.buf.size(), false);
        emit(file, "backspace_ns", "ns", per_op(100000, [&] { e.backspace(); }));
    }
    if (want("undo")) {
        Editor e;
        e.open(file, &err);
        e.move_to(e.buf.line_start(e.buf.line_count() / 3), false);
        for (int k = 0; k < 2000; ++k) {
            e.insert("word ");
            if (k % 7 == 0) e.newline();
            if (k % 50 == 0) e.move_to(e.buf.line_start(rnd() % e.buf.line_count()), false);
        }
        const u64 t0 = now_ns();
        u64 n = 0;
        while (e.undo()) ++n;
        while (e.redo()) ++n;
        emit(file, "undo_redo_step_ns", "ns", static_cast<double>(now_ns() - t0) / static_cast<double>(n ? n : 1));
    }
    if (want("select_all_delete")) {
        Editor e;
        e.open(file, &err);
        const u64 t0 = now_ns();
        e.select_all();
        e.backspace();
        const u64 t1 = now_ns();
        e.undo();
        const u64 t2 = now_ns();
        emit(file, "select_all_delete_ms", "ms", static_cast<double>(t1 - t0) * 1e-6);
        emit(file, "undo_delete_all_ms", "ms", static_cast<double>(t2 - t1) * 1e-6);
        if (e.buf.size() != size) {
            std::fprintf(stderr, "undo did not restore the text\n");
            return 1;
        }
    }
    if (want("paste")) {
        Editor e;
        e.open(file, &err);
        std::string clip = e.buf.text(0, std::min<u64>(size, 8u << 20));
        e.move_to(e.buf.size() / 2, false);
        const u64 t0 = now_ns();
        e.insert(clip);
        emit(file, "paste_mb_per_ms", "MB/ms",
             static_cast<double>(clip.size()) / (1u << 20) / (static_cast<double>(now_ns() - t0) * 1e-6));
    }
    if (want("save")) {
        std::string out = std::string(file) + ".bench-out";
        const u64 t0 = now_ns();
        if (!b.save_file(out.c_str(), &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        emit(file, "save_ms", "ms", static_cast<double>(now_ns() - t0) * 1e-6);
        std::remove(out.c_str());
    }
#if defined(BLIT_FAKE_LSP)
    // The language server client, against a server that answers at once and
    // predictably (tests/fake_lsp.cpp). Asked for by name only: it starts a
    // process. What matters is the main thread: what an edit costs with a
    // server listening, and what taking in the server's answers costs.
    if (only && !std::strcmp(only, "lsp")) {
        auto wait_for = [](Lsp& l, u32 kinds, int ms = 10000) {
            const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;
            u32 got = 0;
            for (;;) {
                got |= l.poll();
                if ((got & kinds) || now_ns() >= until) return got;
                l.wait(5);
            }
        };
        auto median = [](std::vector<double> v) {
            std::sort(v.begin(), v.end());
            return v.empty() ? 0.0 : v[v.size() / 2];
        };
        for (const bool utf16 : {false, true}) {
            Editor e;
            e.open(file, &err);
            LspServer fake;
            fake.name = "fake";
            fake.command = {BLIT_FAKE_LSP, "--items", "5000", "--quiet"};
            if (!utf16) fake.command.push_back("--utf8");
            fake.languages = {"cpp"};
            Lsp lsp;
            const u64 t0 = now_ns();
            if (!lsp.attach(e.buf, file, "cpp", {fake})) {
                std::fprintf(stderr, "cannot start the test language server\n");
                return 1;
            }
            const u64 t_attach = now_ns();
            e.listen(&lsp);
            wait_for(lsp, Lsp::kState);
            const u64 t_ready = now_ns();
            wait_for(lsp, Lsp::kDiagnostics);
            const u64 t_diag = now_ns();
            const std::string tag = utf16 ? "_utf16" : "";
            if (!utf16) {
                emit(file, "lsp_attach_main_thread_us", "us", static_cast<double>(t_attach - t0) * 1e-3);
                emit(file, "lsp_start_to_ready_ms", "ms", static_cast<double>(t_ready - t0) * 1e-6);
                emit(file, "lsp_ready_to_diagnostics_ms", "ms", static_cast<double>(t_diag - t_ready) * 1e-6);
                emit(file, "lsp_diagnostics", "count", static_cast<double>(lsp.diagnostics().size()));
            }

            // Typing with the server listening: the edit itself, the change
            // message, and shifting the diagnostics. A fixed number of
            // keystrokes, at a rate no person reaches; the server works
            // through them afterwards.
            e.move_to(e.buf.line_start(e.buf.line_count() / 2), false);
            static const char text[] = "the quick brown fox jumps over the lazy dog\n";
            constexpr u64 kKeys = 20000;
            const u64 k0 = now_ns();
            for (u64 n = 0; n < kKeys; ++n) e.insert(std::string_view(&text[n % (sizeof text - 1)], 1));
            emit(file, ("lsp_keystroke_main_thread_ns" + tag).c_str(), "ns", static_cast<double>(now_ns() - k0) / kKeys);
            // An answer to a question asked now comes after the server has
            // dealt with every keystroke.
            lsp.hover(0);
            wait_for(lsp, Lsp::kHover, 60000);

            if (!utf16) {
                // Completion with 5000 candidates: from asking to the list
                // being ready, and how long the main thread spends taking it in.
                std::vector<double> round, take;
                for (int i = 0; i < 15; ++i) {
                    const u64 a = now_ns();
                    lsp.complete(e.cursor(), 0);
                    for (;;) {
                        lsp.wait(1000);
                        const u64 p0 = now_ns();
                        const u32 got = lsp.poll();
                        const u64 p1 = now_ns();
                        if (got & Lsp::kCompletion) {
                            round.push_back(static_cast<double>(p1 - a) * 1e-6);
                            take.push_back(static_cast<double>(p1 - p0) * 1e-3);
                            break;
                        }
                        if (p1 - a > 10'000'000'000ull) break;
                    }
                }
                emit(file, "lsp_completion_items", "count", static_cast<double>(lsp.completions().size()));
                emit(file, "lsp_completion_roundtrip_ms", "ms", median(round));
                emit(file, "lsp_completion_take_in_main_thread_us", "us", median(take));
                // Narrowing the list as a letter is typed.
                const std::vector<CompletionItem>& items = lsp.completions();
                std::vector<std::pair<int, u32>> shown;
                for (const char* typed : {"i", "it", "item_1", "ivl"}) {
                    emit(file, (std::string("lsp_filter_5000_us_") + typed).c_str(), "us", 1e-3 * per_op(200, [&] {
                             shown.clear();
                             for (u32 i = 0; i < items.size(); ++i) {
                                 const int score = lsp_match(typed, items[i].filter);
                                 if (score >= 0) shown.push_back({score, i});
                             }
                             std::stable_sort(shown.begin(), shown.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
                             sink = shown.size();
                         }));
                }
            }
            e.unlisten(&lsp);
            lsp.detach();
        }

        // JSON: a completion list of 5000 items as a server would send it.
        json::Writer w;
        w.begin_object().member("jsonrpc", "2.0").member("id", 7).key("result").begin_object().member("isIncomplete", false).key("items").begin_array();
        for (int i = 0; i < 5000; ++i) {
            const std::string label = "item_" + std::to_string(i) + "_value";
            w.begin_object().member("label", label).member("kind", 6).member("detail", "std::vector<std::string>").member("sortText", label);
            w.key("textEdit").begin_object().key("range").begin_object();
            w.key("start").begin_object().member("line", 120).member("character", 4).end_object();
            w.key("end").begin_object().member("line", 120).member("character", 9).end_object();
            w.end_object().member("newText", label).end_object().end_object();
        }
        w.end_array().end_object().end_object();
        const std::string message = w.out;
        json::Doc doc;
        const double parse_ns = per_op(50, [&] {
            doc.parse(message);
            sink = doc.node_count();
        });
        emit(file, "json_parse_mb_per_s", "MB/s", static_cast<double>(message.size()) / (1u << 20) / (parse_ns * 1e-9));
        emit(file, "json_parse_completion_5000_ms", "ms", parse_ns * 1e-6);
        std::string out;
        const double quote_ns = per_op(50, [&] {
            out.clear();
            json::quote(out, message);
            sink = out.size();
        });
        emit(file, "json_quote_mb_per_s", "MB/s", static_cast<double>(message.size()) / (1u << 20) / (quote_ns * 1e-9));
    }
#endif

    if (want("load")) emit(file, "rss_peak_mb", "MB", rss_mb());
    return 0;
}

}  // namespace

// Stamps the wall clock and execs the program, so it can report the time
// from exec to its first frame (process creation and dynamic linking included).
int launch(int argc, char** argv) {
    static char stamp[64];
    timespec ts;
    std::timespec_get(&ts, TIME_UTC);
    std::snprintf(stamp, sizeof stamp, "%lld.%09ld", static_cast<long long>(ts.tv_sec), ts.tv_nsec);
    std::vector<char*> args(argv, argv + argc);
    static char flag[] = "--launch-wall";
    args.push_back(flag);
    args.push_back(stamp);
    args.push_back(nullptr);
    execv(args[0], args.data());
    std::perror(args[0]);
    return 1;
}

// The finder on a real folder, as the editor uses it: the folder read, then
// searches through the worker (text on several threads). Each search is
// timed from asking to the answer being there.
int tree(const char* dir, int argc, char** words) {
    Finder f(&finder_hooks());
    const u64 t0 = now_ns();
    f.index(dir);
    f.wait_idle();
    const double walk_ms = static_cast<double>(now_ns() - t0) * 1e-6;
    const std::shared_ptr<const FileIndex> ix = f.files();
    emit(dir, "tree_files", "count", static_cast<double>(ix->size()));
    emit(dir, "tree_read_ms", "ms", walk_ms);
    emit(dir, "tree_names_bytes", "bytes", static_cast<double>(ix->names.size()));
    // (The folder is read again before each search, so that each is a
    // first search: one typed onto the last is narrowed to what that found.)
    auto ask = [&](bool text, const char* typed) {
        double best = 1e30;
        for (int i = 0; i < 5; ++i) {
            f.cancel();  // (or the folder read again is searched again)
            f.index(dir);
            f.wait_idle();
            const u64 t = now_ns();
            text ? f.find_text(typed) : f.find_names(typed);
            f.wait_idle();
            best = std::min(best, static_cast<double>(now_ns() - t) * 1e-6);
        }
        const std::shared_ptr<const FindResults> r = f.results();
        emit(dir, (std::string(text ? "tree_text_ms " : "tree_names_ms ") + typed).c_str(), "ms", best);
        emit(dir, (std::string(text ? "tree_text_lines " : "tree_names_matched ") + typed).c_str(), "count", static_cast<double>(r->matched));
        // Typed a letter at a time, each search waited for: all of them together.
        double typing = 1e30;
        for (int i = 0; i < 3; ++i) {
            f.cancel();
            f.index(dir);
            f.wait_idle();
            const u64 t = now_ns();
            for (size_t k = 1; k <= std::strlen(typed); ++k) {
                const std::string part(typed, k);
                text ? f.find_text(part) : f.find_names(part);
                f.wait_idle();
            }
            typing = std::min(typing, static_cast<double>(now_ns() - t) * 1e-6);
        }
        emit(dir, (std::string(text ? "tree_text_typed_ms " : "tree_names_typed_ms ") + typed).c_str(), "ms", typing);
        // Then taken back a letter at a time (Backspace), down to two letters.
        double back = 1e30;
        for (int i = 0; i < 3; ++i) {
            f.cancel();
            f.index(dir);
            f.wait_idle();
            for (size_t k = 1; k <= std::strlen(typed); ++k) {
                text ? f.find_text(std::string(typed, k)) : f.find_names(std::string(typed, k));
                f.wait_idle();
            }
            const u64 t = now_ns();
            for (size_t k = std::strlen(typed); k-- > 2;) {
                text ? f.find_text(std::string(typed, k)) : f.find_names(std::string(typed, k));
                f.wait_idle();
            }
            back = std::min(back, static_cast<double>(now_ns() - t) * 1e-6);
        }
        emit(dir, (std::string(text ? "tree_text_backspaced_ms " : "tree_names_backspaced_ms ") + typed).c_str(), "ms", back);
    };
    ask(false, "stdio");
    ask(false, "nsstr h");
    ask(false, "zqzqzq");
    for (int i = 0; i < argc; ++i) ask(true, words[i]);
    return 0;
}

// The notes' index (notesindex.hpp): notes of about 3 KB, a hundred to a
// folder, with what notes have in them, in DIR/notes, made once and used
// again; the index made from nothing, looked through with nothing changed,
// a note written by another program and by blit until a search finds what
// is new in it, searches, queries in a note, and links between notes.
int notes(const char* top, int n) {
    namespace fs = std::filesystem;
    const std::string dir = std::string(top) + "/notes", cache = std::string(top) + "/notes-cache", db = notes_db_path(cache, dir);
    std::vector<std::string> vocabulary;
    while (vocabulary.size() < 20'000) {
        std::string w;
        for (u64 k = 3 + rnd() % 8; k > 0; --k) w += static_cast<char>('a' + rnd() % 26);
        vocabulary.push_back(std::move(w));
    }
    // (A few words most of the time, most of them seldom, as in any text.)
    const auto word = [&]() -> const std::string& { return vocabulary[rnd() % (1 + rnd() % (1 + rnd() % vocabulary.size()))]; };
    const auto path = [&](int k) { return dir + "/topic " + std::to_string(k / 100) + "/note " + std::to_string(k) + ".md"; };
    u64 bytes = 0;
    for (int k = 0; k < n; ++k) {
        std::error_code ec;
        if (const u64 size = fs::file_size(path(k), ec); !ec) {
            bytes += size;
            continue;
        }
        std::string t = "---\ntags: [topic/" + std::to_string(k / 100) + "]\naliases: [" + word() + " " + word() + "]\ndate: 2026-12-18\nstatus: " + std::string(k % 3 ? "to read" : "done") + "\nrating: " + std::to_string(k % 5 + 1) + "\nyear: " + std::to_string(1960 + k % 60) + "\n---\n# " + word() + "\n\n";
        for (int p = 0; p < 8; ++p) {
            for (int w = 0; w < 45; ++w) t += word() + (w % 12 == 11 ? "\n" : " ");
            t += "[[note " + std::to_string(rnd() % static_cast<u64>(n)) + "]] #" + word() + " and $x_" + std::to_string(p) + "^2$.\n\n";
        }
        t += "- [ ] " + word() + " due:2026-0" + std::to_string(1 + rnd() % 9) + "-15\n- [x] " + word() + "\n\n```python\nprint(" + word() + ")\n```\n\n> [!note] " + word() + "\n> " + word() + "\n";
        fs::create_directories(fs::path(path(k)).parent_path(), ec);
        if (std::string err; !fs_write(path(k), t, &err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
        bytes += t.size();
    }
    fs::remove_all(fs::path(db).parent_path());
    const auto ms_since = [](u64 t0) { return static_cast<double>(now_ns() - t0) * 1e-6; };
    const auto settle = [](const NotesIndex& ix) {
        while (ix.busy()) ::usleep(200);
    };
    // How many notes and lines a question finds, once it is answered.
    const auto found = [](NotesIndex& ix, const std::string& typed) {
        std::mutex mu;
        std::condition_variable cv;
        bool done = false;
        std::vector<NoteHit> hits;
        ix.ask([&](NotesAll* notes_db) {
            std::vector<NoteHit> h;
            if (notes_db) notes_db->find(notes_query(typed), 200, &h);
            std::lock_guard lock(mu);
            hits = std::move(h);
            done = true;
            cv.notify_all();
        });
        std::unique_lock lock(mu);
        cv.wait(lock, [&] { return done; });
        return hits;
    };
    emit(dir.c_str(), "notes_files", "count", n);
    emit(dir.c_str(), "notes_text_mb", "MB", static_cast<double>(bytes) / 1e6);
    u64 t0 = now_ns();
    NotesIndex ix(dir, cache, {});
    settle(ix);
    emit(dir.c_str(), "notes_cold_ms", "ms", ms_since(t0));
    std::error_code ec;
    emit(dir.c_str(), "notes_index_mb", "MB", static_cast<double>(fs::file_size(db, ec)) / 1e6);
    t0 = now_ns();
    ix.look();
    settle(ix);
    emit(dir.c_str(), "notes_unchanged_ms", "ms", ms_since(t0));
    // A note with a new word in it, until the word is found: the slowest of
    // each lot (heard from the system, then told by blit's own save).
    for (const bool told : {false, true}) {
        double worst = 0;
        for (int k = 0; k < 20; ++k) {
            const std::string at = path(static_cast<int>(rnd() % static_cast<u64>(n))), mine = "changed" + std::to_string(now_ns());
            std::string was, err;
            fs_read(at, &was);
            t0 = now_ns();
            if (!fs_write(at, was + mine + "\n", &err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
            if (told) ix.saved(at);
            while (found(ix, mine).empty())
                if (ms_since(t0) > 10'000) return std::fprintf(stderr, "a changed note was not found in 10 s\n"), 1;
            worst = std::max(worst, ms_since(t0));
            (void)fs_write(at, was, &err);
            ::usleep(20'000);
            settle(ix);
        }
        emit(dir.c_str(), told ? "notes_saved_worst_ms" : "notes_changed_worst_ms", "ms", worst);
    }
    for (const std::string& typed : {std::string("a"), vocabulary[0], vocabulary[1] + " " + vocabulary[5], vocabulary[19'000], std::string("tag:topic/7"), vocabulary[0] + " path:\"topic 1\"", std::string()}) {
        double best = 1e30;
        size_t lines = 0;
        std::string name = typed.empty() ? "(the last changed)" : typed;
        std::erase(name, '"');
        for (int k = 0; k < 5; ++k) {
            t0 = now_ns();
            lines = found(ix, typed).size();
            best = std::min(best, ms_since(t0));
        }
        emit(dir.c_str(), ("notes_find_ms " + name).c_str(), "ms", best);
        emit(dir.c_str(), ("notes_find_lines " + name).c_str(), "count", static_cast<double>(lines));
    }
    // Queries in a note, asked and written out as it shows them.
    for (const auto& [name, block] : {std::pair("all, by rating", "notes:\nwhere: rating >= 4 and status != done\nsort: rating down, year\nshow: rating, year, status\n"),
                                      std::pair("tag and changed", "notes: tag:topic/7\nwhere: changed > 2020-01-01\nshow: changed\n"),
                                      std::pair("tasks due, by note", "tasks:\nwhere: due <= 2026-06-30 and rating > 2\ngroup: note\n"), std::pair("by tags", "notes:\nwhere: tags = topic and year < 2000\ngroup: year\n")}) {
        double best = 1e30;
        for (int k = 0; k < 5; ++k) {
            std::mutex mu;
            std::condition_variable cv;
            bool done = false;
            t0 = now_ns();
            ix.query([&](NotesAll* all) {
                const std::string md = note_query_markdown(note_query_ask(all, {block, "a.md", nullptr, "2026-06-01"}), block, dir, "2026-06-01", true);
                std::lock_guard lock(mu);
                done = md.contains("The first 200 of") || md.contains(" notes\n");
                if (!done) std::fprintf(stderr, "%s: %s\n", name, md.substr(0, 300).c_str()), done = true;
                cv.notify_all();
            });
            std::unique_lock lock(mu);
            cv.wait(lock, [&] { return done; });
            best = std::min(best, ms_since(t0));
        }
        emit(dir.c_str(), ("notes_query_ms " + std::string(name)).c_str(), "ms", best);
    }
    // All of them as a table: its columns chosen, every row with its cells.
    for (int first = 1; first >= 0; --first) {
        double best = 1e30;
        for (int k = 0; k < 3; ++k) {
            std::promise<size_t> rows;
            t0 = now_ns();
            ix.query([&](NotesAll* all) {
                const NoteQueryAsk ask{"notes:\nsort: rating down\nshow: rating, year, status, tags\n", "a.md", nullptr, "2026-06-01", 100'000, true};
                rows.set_value(first ? note_query_shows(all, {"notes:\n", "a.md", nullptr, "2026-06-01"}).size() : note_query_ask(all, ask).rows.size());
            });
            if (!rows.get_future().get()) std::fprintf(stderr, "a table with no rows\n");
            best = std::min(best, ms_since(t0));
        }
        emit(dir.c_str(), first ? "notes_table_columns_ms" : "notes_table_ms", "ms", best);
    }
    // Links between them: the names read, one completed, what links to a
    // note and what only names it, and what a rename finds to change.
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    ix.look_up([&](NotesAll* notes_db) {
        if (notes_db) {
            const auto timed = [&](const char* what, auto&& work) {
                double best = 1e30;
                for (int k = 0; k < 3; ++k) {
                    const u64 at = now_ns();
                    work();
                    best = std::min(best, ms_since(at));
                }
                emit(dir.c_str(), what, "ms", best);
            };
            const std::vector<NoteInfo> infos = notes_db->notes();
            NoteNames names;
            size_t sum = 0;
            bool more = false;
            timed("notes_names_ms", [&] { names = NoteNames(infos, dir); });
            for (const char* typed : {"", "n", "note 7", "nt99", "zzz"}) timed(("notes_complete_ms " + std::string(*typed ? typed : "(nothing)")).c_str(), [&] { sum += note_complete(names, typed, 100).size(); });
            timed("notes_backlinks_ms", [&] { sum += notes_db->links_to("topic 0/note 7.md", names).size(); });
            timed("notes_mentions_ms", [&] { sum += notes_db->mentions("topic 0/note 7.md", names, 200, &more).size(); });
            // What the Notes tab asks as the cursor comes to rest: a name few notes have, one that all do, and a tag.
            for (const char* name : {"nt99_x", "Note"}) {
                NotePlace place;
                place.path = "/src/lexer.cpp";
                place.tags = {"topic1"};
                note_place_code(&place, name, 0, {}, "cpp");
                std::vector<NoteHere> about;
                timed(("notes_here_ms " + std::string(name)).c_str(), [&] { (void)notes_db->here(place, NoteNames({}, dir), &about), sum += about.size(); });
            }
            timed("notes_rename_finds_ms", [&] {
                const NoteMoved how = note_moved(infos, {{"topic 0/note 7.md", "topic 1/renamed.md"}}, dir);
                notes_db->each_link([&](const std::string& in, const NoteLink& l) { sum += note_link_moved(l, in, how); });
            });
            emit(dir.c_str(), "notes_links_found", "count", static_cast<double>(sum));
        }
        std::lock_guard lock(mu);
        done = true;
        cv.notify_all();
    });
    std::unique_lock lock(mu);
    cv.wait(lock, [&] { return done; });
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 3 && !std::strcmp(argv[1], "notes")) return notes(argv[2], argc > 3 ? std::max(1, std::atoi(argv[3])) : 10'000);
    if (argc >= 3 && !std::strcmp(argv[1], "tree")) return tree(argv[2], argc - 3, argv + 3);
    if (argc >= 3 && !std::strcmp(argv[1], "launch")) return launch(argc - 2, argv + 2);
    if (argc >= 3 && !std::strcmp(argv[1], "gen")) return gen(argv[2]);
    if (argc >= 3 && !std::strcmp(argv[1], "run")) return run(argv[2], argc > 3 ? argv[3] : nullptr);
    std::fprintf(stderr, "usage: blit_bench gen DIR | run FILE [name] | notes DIR [how many] | tree DIR [words to search for] | launch PROGRAM [args]\n");
    return 2;
}
