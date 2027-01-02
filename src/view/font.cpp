#include "font.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#if BLIT_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

#if defined(__APPLE__)
#include "emoji_mac.h"
#endif

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_ADVANCES_H
#include FT_MULTIPLE_MASTERS_H
#include FT_SYNTHESIS_H

#include "paths.hpp"
#include "process.hpp"
#include "shape.hpp"
#include "threadstart.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

const char* const kDefaultFonts[] = {
#if defined(__APPLE__)
    "/System/Library/Fonts/SFNSMono.ttf",
    "/System/Library/Fonts/Menlo.ttc",
    "/System/Library/Fonts/Monaco.ttf",
#elif defined(_WIN32)
    "C:\\Windows\\Fonts\\consola.ttf",
    "C:\\Windows\\Fonts\\cour.ttf",
#else
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
    "/usr/share/fonts/dejavu-sans-mono-fonts/DejaVuSansMono.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
    "/usr/share/fonts/liberation-mono/LiberationMono-Regular.ttf",
    "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
#endif
};

// Tried in order for characters the main font does not have (and then,
// with fontconfig, whatever font it knows that has them).
const char* const kFallbackFonts[] = {
#if defined(__APPLE__)
    // (Font asks CoreText first, by the languages the user prefers, so that
    // Japanese is not drawn in this Chinese design: Font::fallback_for.)
    "/System/Library/Fonts/Menlo.ttc",
    "/System/Library/Fonts/Hiragino Sans GB.ttc",
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    "/System/Library/Fonts/Apple Symbols.ttf",
#elif defined(_WIN32)
    "C:\\Windows\\Fonts\\seguisym.ttf",
    "C:\\Windows\\Fonts\\msgothic.ttc",
    "C:\\Windows\\Fonts\\msyh.ttc",
#else
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",
#endif
};

constexpr u32 kEmpty = 0xFFFFFFFFu;
constexpr u32 kNoSlot = 0xFFFFFFFFu;  // alloc_slots() while the atlas is held and full
constexpr u64 kEmptyMark = ~0ull;

u32 hash_u32(u32 x) { return (x * 2654435761u) >> 7; }
u32 hash_u64(u64 x) { return static_cast<u32>((x * 0x9E3779B97F4A7C15ull) >> 40); }

int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// Generations are numbered across every font there is (one is made on a
// thread at startup): a font made to take another's place, for a new size
// or other features, starts at a number the old one never had, so that
// what was kept from the old one's slots is made again.
std::atomic<u32> g_generation{0};

// ---------------------------------------------------------------- finding fonts

// "Victor Mono", "VictorMono-Regular" and "victor_mono" all become "victormono".
// (Letters outside ASCII stay as they are: a family may be named in those alone.)
std::string squash(std::string_view s) {
    std::string out;
    for (char c : s)
        if (static_cast<unsigned char>(c) >= 0x80) out += c;
        else if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> font_dirs() {
    std::vector<std::string> d;
    const std::string home = home_dir();
#if defined(__APPLE__)
    if (!home.empty()) d.push_back(home + "/Library/Fonts");
    d.push_back("/Library/Fonts");
    d.push_back("/System/Library/Fonts");
#elif defined(_WIN32)
    if (const char* local = std::getenv("LOCALAPPDATA")) d.push_back(std::string(local) + "\\Microsoft\\Windows\\Fonts");
    if (const char* win = std::getenv("WINDIR")) d.push_back(std::string(win) + "\\Fonts");
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME")) d.push_back(std::string(xdg) + "/fonts");
    if (!home.empty()) {
        d.push_back(home + "/.local/share/fonts");
        d.push_back(home + "/.fonts");
    }
    d.push_back("/usr/local/share/fonts");
    d.push_back("/usr/share/fonts");
#endif
    return d;
}

bool looks_like_path(const std::string& s) {
    if (s.find('/') != std::string::npos || s.find('\\') != std::string::npos) return true;
    const size_t dot = s.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string ext = squash(s.substr(dot));
    return ext == "ttf" || ext == "otf" || ext == "ttc" || ext == "otc";
}

// Calls visit(path, file name) for every file under dir, subfolders included.
// (Plain OS calls: std::filesystem would pull the whole locale library into
// the program and slow every launch.)
template <class Visit>
void walk_files(const std::string& dir, Visit&& visit, int depth = 0) {
    if (depth > 6) return;
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::string name = fd.cFileName;
        if (name == "." || name == "..") continue;
        const std::string full = dir + "\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) walk_files(full, visit, depth + 1);
        else visit(full, name);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (const dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        const std::string full = dir + "/" + name;
        bool is_dir = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
            struct stat st;
            is_dir = stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        }
        if (is_dir) walk_files(full, visit, depth + 1);
        else visit(full, name);
    }
    closedir(d);
#endif
}

#if BLIT_FONTCONFIG
// fontconfig started, once, before its first use on any thread. Left to
// start by itself it reads its setup on each thread that asks at the same
// time and keeps one: the first font and the thread that lists the
// characters (installed_chars) ask together. The later one waits instead.
// (A reference taken and given back, not FcInit alone: that makes its lock
// too, which it hands between threads by an atomic exchange that
// ThreadSanitizer, blind to a library not built with it, calls a race.)
void fc_ready() {
    static std::once_flag once;
    std::call_once(once, [] { FcConfigDestroy(FcConfigReference(nullptr)); });
}

// fontconfig's best fit for a family ("monospace", "Victor Mono") and
// style: its file, the face in it, and the names its family goes by.
// fontconfig always has an answer, the system's default font if nothing
// better, so the caller looks at the names.
bool fc_match(const std::string& family, const std::string& style, std::string* path, int* index, std::vector<std::string>* families) {
    fc_ready();
    FcPattern* want = FcPatternCreate();
    if (!want) return false;
    FcPatternAddString(want, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
    if (!style.empty()) FcPatternAddString(want, FC_STYLE, reinterpret_cast<const FcChar8*>(style.c_str()));
    FcConfigSubstitute(nullptr, want, FcMatchPattern);
    FcDefaultSubstitute(want);
    FcResult result;
    FcPattern* got = FcFontMatch(nullptr, want, &result);
    FcPatternDestroy(want);
    if (!got) return false;
    FcChar8* file = nullptr;
    const bool ok = FcPatternGetString(got, FC_FILE, 0, &file) == FcResultMatch && file;
    if (ok) {
        *path = reinterpret_cast<const char*>(file);
        int i = 0;
        *index = FcPatternGetInteger(got, FC_INDEX, 0, &i) == FcResultMatch ? i : 0;  // (FreeType reads a named instance in the high bits too)
        FcChar8* name = nullptr;
        for (int k = 0; FcPatternGetString(got, FC_FAMILY, k, &name) == FcResultMatch; ++k) families->push_back(reinterpret_cast<const char*>(name));
    }
    FcPatternDestroy(got);
    return ok;
}
#if !defined(__APPLE__)
// A family fontconfig has under that very name (not its nearest fit).
bool fc_exact(const std::string& family, std::string* path, int* index) {
    std::string p;
    int i = 0;
    std::vector<std::string> names;
    if (!fc_match(family, "", &p, &i, &names)) return false;
    for (const std::string& name : names)
        if (squash(name) == squash(family)) {
            *path = p;
            *index = i;
            return true;
        }
    return false;
}

// The desktop's monospace font: GNOME's setting ("Adwaita Mono 11", used by
// its kin too) or KDE's ("Hack,10,-1,5,50,..."), as a family name. Asked
// only on those desktops, and only when no font is set.
std::string desktop_mono(std::string* desktop) {
    const char* env = std::getenv("XDG_CURRENT_DESKTOP");
    const std::string d = env ? env : "";
    auto has = [&](const char* w) { return d.find(w) != std::string::npos; };
    if (has("KDE")) {
        const char* home = std::getenv("XDG_CONFIG_HOME");
        std::string file = home && *home ? std::string(home) : std::string(std::getenv("HOME") ? std::getenv("HOME") : "") + "/.config";
        file += "/kdeglobals";
        if (FILE* f = std::fopen(file.c_str(), "r")) {
            char line[512];
            bool general = false;
            std::string got;
            while (std::fgets(line, sizeof line, f)) {
                std::string l = line;
                if (!l.empty() && l[0] == '[') general = l.starts_with("[General]");
                else if (general && l.starts_with("fixed=")) got = l.substr(6, l.find(',') == std::string::npos ? std::string::npos : l.find(',') - 6);
            }
            std::fclose(f);
            if (!got.empty()) {
                *desktop = "KDE";
                return got;
            }
        }
        return {};
    }
    if (!(has("GNOME") || has("Unity") || has("Pantheon") || has("Budgie") || has("Cinnamon") || has("MATE") || has("XFCE"))) return {};
    std::string v;
    ProcessSpec gsettings;
    gsettings.argv = {"gsettings", "get", "org.gnome.desktop.interface", "monospace-font-name"};
    if (process_run(gsettings, &v, 5000) != 0) v.clear();
    while (!v.empty() && (v.back() == '\n' || v.back() == ' ')) v.pop_back();
    if (v.size() < 2 || v.front() != '\'' || v.back() != '\'') return {};
    v = v.substr(1, v.size() - 2);
    const size_t sp = v.find_last_of(' ');  // the size goes
    if (sp != std::string::npos && v.find_first_not_of("0123456789.", sp + 1) == std::string::npos) v.resize(sp);
    *desktop = "GNOME";
    return v;
}
#endif
#endif

bool find_font_in(FT_Library lib, const std::string& family, const std::string& style, std::string* path, int* index) {
    const std::string want = squash(family), want_style = squash(style.empty() ? "Regular" : style);
    if (want.empty()) return false;
#if BLIT_FONTCONFIG
    // fontconfig knows every font's names without opening any; when it has
    // the family (by one of its names), that is the answer.
    {
        std::string p;
        int i = 0;
        std::vector<std::string> names;
        if (fc_match(family, style, &p, &i, &names))
            for (const std::string& name : names)
                if (squash(name) == want) {
                    *path = p;
                    *index = i;
                    return true;
                }
    }
#endif

    // Font files whose name mentions the family are opened first; that is
    // nearly always enough and avoids opening every font on the system.
    struct File {
        std::string path;
        int rank;
    };
    std::vector<File> named, others;
    for (const std::string& dir : font_dirs()) {
        walk_files(dir, [&](const std::string& full, const std::string& file) {
            const size_t dot = file.rfind('.');
            if (dot == std::string::npos) return;
            const std::string ext = squash(file.substr(dot));
            if (ext != "ttf" && ext != "otf" && ext != "ttc" && ext != "otc") return;
            const std::string name = squash(file.substr(0, dot));
            if (name.find(want) != std::string::npos)
                named.push_back({full, name.find(want_style) != std::string::npos ? 0 : 1});
            else
                others.push_back({full, 2});
        });
    }
    std::stable_sort(named.begin(), named.end(), [](const File& a, const File& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.path.size() < b.path.size();
    });

    int best = 0;
    auto consider = [&](const std::vector<File>& files) {
        for (const File& file : files) {
            FT_Face f;
            if (FT_New_Face(lib, file.path.c_str(), 0, &f)) continue;
            const int faces = static_cast<int>(f->num_faces);
            for (int i = 0; i < faces; ++i) {
                if (i > 0) {
                    FT_Done_Face(f);
                    if (FT_New_Face(lib, file.path.c_str(), i, &f)) {
                        f = nullptr;
                        break;
                    }
                }
                const std::string fam = squash(f->family_name ? f->family_name : "");
                const std::string sty = squash(f->style_name ? f->style_name : "");
                int score = 0;
                if (fam == want) score = 100;
                else if (fam.starts_with(want)) score = 70 - std::min<int>(20, static_cast<int>(fam.size() - want.size()));
                else if (fam.find(want) != std::string::npos) score = 40;
                if (score == 0) continue;
                if (sty == want_style) score += 30;
                else if (want_style == "regular" && (sty == "book" || sty == "roman" || sty == "normal")) score += 25;
                if (FT_IS_FIXED_WIDTH(f)) score += 10;
                if (score > best) {
                    best = score;
                    *path = file.path;
                    *index = i;
                }
            }
            if (f) FT_Done_Face(f);
            if (best >= 140) return;  // exact family, exact style, fixed width
        }
    };
    consider(named);
    if (best == 0) consider(others);  // the file name gave no hint: look inside everything
    return best > 0;
}

// Looks for another face of the same family: `family` exactly, and a style
// name out of `styles` (all squashed; the most wanted style first). A
// family's files sit together and their names start alike, so only files in
// the main face's folder whose names start like its own are opened.
bool find_sibling(FT_Library lib, const std::string& main_path, const std::string& family,
                  const std::string& main_style, const std::vector<std::string>& styles, std::string* path, int* index) {
    const size_t slash = main_path.find_last_of("/\\");
    const std::string dir = slash == std::string::npos ? "." : main_path.substr(0, slash);
    auto stem_of = [](const std::string& file) {
        const size_t dot = file.rfind('.');
        return squash(dot == std::string::npos ? file : file.substr(0, dot));
    };
    // "VictorMono-Regular.ttf" -> "victormono"
    std::string prefix = stem_of(main_path.substr(slash == std::string::npos ? 0 : slash + 1));
    for (const std::string& tail : {main_style, std::string("regular")}) {
        if (tail.empty() || prefix.size() <= tail.size() || !prefix.ends_with(tail)) continue;
        prefix.resize(prefix.size() - tail.size());
        break;
    }

    struct File {
        std::string path;
        int rank;  // 0: the name is exactly what a face of that style would be called
    };
    std::vector<File> files;
    walk_files(
        dir,
        [&](const std::string& full, const std::string& file) {
            const size_t dot = file.rfind('.');
            if (dot == std::string::npos) return;
            const std::string ext = squash(file.substr(dot));
            if (ext != "ttf" && ext != "otf" && ext != "ttc" && ext != "otc") return;
            const std::string name = stem_of(file);
            if (!name.starts_with(prefix)) return;
            const std::string rest = name.substr(prefix.size());
            files.push_back({full, std::find(styles.begin(), styles.end(), rest) != styles.end() ? 0 : 1});
        },
        6);  // this folder only: one level deeper is past the limit
    std::stable_sort(files.begin(), files.end(), [](const File& a, const File& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.path.size() < b.path.size();
    });

    size_t best = styles.size();
    for (const File& file : files) {
        FT_Face f;
        if (FT_New_Face(lib, file.path.c_str(), 0, &f)) continue;
        const int faces = static_cast<int>(f->num_faces);
        for (int i = 0; i < faces; ++i) {
            if (i > 0) {
                FT_Done_Face(f);
                if (FT_New_Face(lib, file.path.c_str(), i, &f)) {
                    f = nullptr;
                    break;
                }
            }
            if (squash(f->family_name ? f->family_name : "") != family) continue;
            const size_t at = static_cast<size_t>(
                std::find(styles.begin(), styles.end(), squash(f->style_name ? f->style_name : "")) - styles.begin());
            if (at < best) {
                best = at;
                *path = file.path;
                *index = i;
            }
        }
        if (f) FT_Done_Face(f);
        if (best == 0) break;
    }
    return best < styles.size();
}

// Moves a variable font to a bold weight. False if it has no weight axis, or
// no room on it to get noticeably bolder.
bool set_bold_weight(FT_Library lib, FT_Face f) {
    if (!FT_HAS_MULTIPLE_MASTERS(f)) return false;
    FT_MM_Var* mm = nullptr;
    if (FT_Get_MM_Var(f, &mm)) return false;
    bool ok = false;
    std::vector<FT_Fixed> coords(mm->num_axis);
    if (!FT_Get_Var_Design_Coordinates(f, mm->num_axis, coords.data())) {
        for (FT_UInt a = 0; a < mm->num_axis; ++a) {
            if (mm->axis[a].tag != FT_MAKE_TAG('w', 'g', 'h', 't')) continue;
            const double now = static_cast<double>(coords[a]) / 65536.0, top = static_cast<double>(mm->axis[a].maximum) / 65536.0;
            if (top < now + 150) break;
            coords[a] = static_cast<FT_Fixed>(std::min(top, std::max(700.0, now + 200)) * 65536.0);
            ok = !FT_Set_Var_Design_Coordinates(f, mm->num_axis, coords.data());
            break;
        }
    }
    FT_Done_MM_Var(lib, mm);
    return ok;
}

#if BLIT_FONTCONFIG
// Every character some installed font (not a colour one) has, made once,
// on a thread of its own as the first font is made. fontconfig's sort is
// then not asked about a character no font has: a Japanese file where no
// CJK font is installed would otherwise ask once for each ideograph on
// show, about half a millisecond each with a hundred fonts installed and
// more with thousands, in the middle of a frame.
const FcCharSet* installed_chars() {
    static FcCharSet* const all = [] {
        fc_ready();
        FcCharSet* u = FcCharSetCreate();
        FcPattern* any = FcPatternCreate();
        FcObjectSet* os = FcObjectSetBuild(FC_CHARSET, FC_COLOR, nullptr);
        if (FcFontSet* fs = u && any && os ? FcFontList(nullptr, any, os) : nullptr) {
            for (int i = 0; i < fs->nfont; ++i) {
                FcCharSet* has = nullptr;
                FcBool colour = FcFalse;
                if (FcPatternGetBool(fs->fonts[i], FC_COLOR, 0, &colour) == FcResultMatch && colour) continue;
                if (FcPatternGetCharSet(fs->fonts[i], FC_CHARSET, 0, &has) == FcResultMatch) FcCharSetMerge(u, has, nullptr);
            }
            FcFontSetDestroy(fs);
        }
        if (os) FcObjectSetDestroy(os);
        if (any) FcPatternDestroy(any);
        return u;
    }();
    return all;
}

// Every installed font's file (fontconfig's list, from its cache: no folder walked).
std::vector<std::string> installed_files() {
    std::vector<std::string> out;
    fc_ready();
    FcPattern* any = FcPatternCreate();
    FcObjectSet* os = FcObjectSetBuild(FC_FILE, nullptr);
    if (FcFontSet* fs = any && os ? FcFontList(nullptr, any, os) : nullptr) {
        for (int i = 0; i < fs->nfont; ++i) {
            FcChar8* file = nullptr;
            if (FcPatternGetString(fs->fonts[i], FC_FILE, 0, &file) == FcResultMatch && file) out.emplace_back(reinterpret_cast<const char*>(file));
        }
        FcFontSetDestroy(fs);
    }
    if (os) FcObjectSetDestroy(os);
    if (any) FcPatternDestroy(any);
    return out;
}
#endif

// Whether code can be set in a face: it has the letters, as outlines, and
// each is as wide as the next.
bool mono_face(FT_Face f) {
    if (!FT_IS_SCALABLE(f) || (f->charmap && f->charmap->encoding == FT_ENCODING_MS_SYMBOL)) return false;
    FT_Fixed wide = 0;
    for (FT_ULong c = ' '; c <= '~'; ++c) {
        const FT_UInt g = FT_Get_Char_Index(f, c);
        FT_Fixed w = 0;
        if (!g || FT_Get_Advance(f, g, FT_LOAD_NO_SCALE, &w) || w <= 0 || (wide && w != wide)) return false;
        wide = w;
    }
    return true;
}

}  // namespace

bool same_family(std::string_view a, std::string_view b) { return squash(a) == squash(b); }

std::vector<std::string> mono_families() {
    // Each family by its plainest face: the one its name alone finds.
    struct Plainest {
        std::string name, path;
        int index = 0, rank = 0;
        bool mono = false;
    };
    std::map<std::string, Plainest> families;
    FT_Library lib = nullptr;
    if (FT_Init_FreeType(&lib)) return {};
    bool listed = false;
#if BLIT_FONTCONFIG
    // (fontconfig's list, from its cache: one file opened a family.)
    fc_ready();
    FcPattern* any = FcPatternCreate();
    FcObjectSet* os = FcObjectSetBuild(FC_FAMILY, FC_FILE, FC_INDEX, FC_WEIGHT, FC_SLANT, FC_WIDTH, FC_SCALABLE, FC_COLOR, nullptr);
    if (FcFontSet* fs = any && os ? FcFontList(nullptr, any, os) : nullptr) {
        listed = fs->nfont > 0;
        for (int i = 0; i < fs->nfont; ++i) {
            FcPattern* p = fs->fonts[i];
            FcBool yes = FcFalse;
            if (FcPatternGetBool(p, FC_COLOR, 0, &yes) == FcResultMatch && yes) continue;
            if (FcPatternGetBool(p, FC_SCALABLE, 0, &yes) == FcResultMatch && !yes) continue;
            FcChar8 *file = nullptr, *name = nullptr;
            if (FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch || !file) continue;
            // (A family has a name in each of several languages: the one in ASCII, where there is one.)
            std::string family;
            for (int k = 0; FcPatternGetString(p, FC_FAMILY, k, &name) == FcResultMatch && name; ++k) {
                const std::string n = reinterpret_cast<const char*>(name);
                const bool ascii = std::ranges::all_of(n, [](char ch) { return static_cast<unsigned char>(ch) < 0x80; });
                if (k == 0 || ascii) family = n;
                if (ascii) break;
            }
            int weight = FC_WEIGHT_REGULAR, slant = FC_SLANT_ROMAN, width = FC_WIDTH_NORMAL, index = 0;  // (a variable font's are ranges, and it has the regular)
            FcPatternGetInteger(p, FC_WEIGHT, 0, &weight);
            FcPatternGetInteger(p, FC_SLANT, 0, &slant);
            FcPatternGetInteger(p, FC_WIDTH, 0, &width);
            FcPatternGetInteger(p, FC_INDEX, 0, &index);
            const int rank = std::abs(weight - FC_WEIGHT_REGULAR) + std::abs(slant) + std::abs(width - FC_WIDTH_NORMAL);
            const std::string key = squash(family);
            if (key.empty() || family.starts_with('.')) continue;
            const auto [at, fresh] = families.try_emplace(key);
            if (fresh || rank < at->second.rank) at->second = {family, reinterpret_cast<const char*>(file), index & 0xFFFF, rank, false};
        }
        FcFontSetDestroy(fs);
    }
    if (os) FcObjectSetDestroy(os);
    if (any) FcPatternDestroy(any);
    for (auto& [key, family] : families) {
        FT_Face f = nullptr;
        if (FT_New_Face(lib, family.path.c_str(), family.index, &f)) continue;
        family.mono = mono_face(f);
        FT_Done_Face(f);
    }
#endif
    if (!listed)
        for (const std::string& dir : font_dirs())
            walk_files(dir, [&](const std::string& full, const std::string& file) {
                const size_t dot = file.rfind('.');
                if (dot == std::string::npos) return;
                const std::string ext = squash(file.substr(dot));
                if (ext != "ttf" && ext != "otf" && ext != "ttc" && ext != "otc") return;
                int faces = 1;
                for (int i = 0; i < faces; ++i) {
                    FT_Face f = nullptr;
                    if (FT_New_Face(lib, full.c_str(), i, &f)) break;
                    faces = static_cast<int>(f->num_faces);
                    const std::string name = f->family_name ? f->family_name : "", style = squash(f->style_name ? f->style_name : ""), key = squash(name);
                    const int rank = style.empty() || style == "regular" ? 0 : style == "book" || style == "roman" || style == "normal" ? 1 : 2;
                    if (!key.empty() && !name.starts_with('.')) {  // (a name with a dot first is the system's own, not to be asked for)
                        const auto [at, fresh] = families.try_emplace(key);
                        if (fresh || rank < at->second.rank) at->second = {name, full, i, rank, mono_face(f)};
                    }
                    FT_Done_Face(f);
                }
            });
    FT_Done_FreeType(lib);
    std::vector<std::string> out;
    for (const auto& [key, family] : families)  // (by their names, their case and spaces left out)
        if (family.mono) out.push_back(family.name);
    return out;
}

PrintFaces print_faces(const std::string& family) {
    PrintFaces out;
    FT_Library lib = nullptr;
    if (FT_Init_FreeType(&lib)) return out;
    const auto of_file = [&](const std::string& path, int index) {
        FT_Face f = nullptr;
        if (FT_New_Face(lib, path.c_str(), index, &f)) return false;
        const std::string name = squash(f->family_name ? f->family_name : ""), style = squash(f->style_name ? f->style_name : "");
        const bool scalable = FT_IS_SCALABLE(f);
        FT_Done_Face(f);
        if (!scalable) return false;
        out = {};
        out.regular = {path, index};
        const auto sibling = [&](const std::vector<std::string>& styles, FontFile* to) { find_sibling(lib, path, name, style, styles, &to->path, &to->index); };
        sibling({"bold", "semibold", "demibold", "medium"}, &out.bold);
        sibling({"italic", "oblique", "regularitalic"}, &out.italic);
        sibling({"bolditalic", "boldoblique", "semibolditalic", "mediumitalic"}, &out.bold_italic);
        return true;
    };
    if (!family.empty()) {
        std::string path = looks_like_path(family) ? from_tilde(family) : std::string();
        int index = 0;
        if (!path.empty() || find_font_in(lib, family, "Regular", &path, &index)) of_file(path, index);
    } else {
        // (Files of families known to have all four faces, then what the
        // window's own words are in.)
        static const char* const kText[] = {
            "/System/Library/Fonts/HelveticaNeue.ttc",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        };
        PrintFaces most;
        for (const char* path : kText) {
            if (!of_file(path, 0)) continue;
            if (!out.bold.path.empty() && !out.italic.path.empty()) break;
            if (most.regular.path.empty()) most = out;
            out = {};
        }
        if (out.regular.path.empty()) out = most;
        if (out.regular.path.empty())
            if (const std::string sans = system_sans_font(); !sans.empty()) of_file(sans, 0);
    }
    FT_Done_FreeType(lib);
    return out;
}

// ---------------------------------------------------------------- setup

Font::~Font() {
#if !defined(__APPLE__)
    if (colour_face_) FT_Done_Face(colour_face_);
#endif
    for (Style& st : styles_)
        if (st.own && st.face) FT_Done_Face(st.face);
    for (FT_Face f : fallbacks_) FT_Done_Face(f);
    if (face_) FT_Done_Face(face_);
    if (lib_) FT_Done_FreeType(lib_);
    std::free(pixels_);
    std::free(bmp_);
}

bool Font::init(const FontSpec& spec, std::string* err, std::string* warnings) {
    generation_ = ++g_generation;
#if BLIT_FONTCONFIG
    static std::once_flag warm;  // (installed_chars made while blit starts, before a character needs it)
    std::call_once(warm, [] { thread_start([] { installed_chars(); }).detach(); });
#endif
    if (!gamma_set_) set_gamma(1.0f);  // (coverage as drawn, until set_gamma says otherwise)
    auto warn = [&](const std::string& w) {
        if (warnings && !w.empty()) *warnings += w + "\n";
    };
    if (FT_Init_FreeType(&lib_)) {
        if (err) *err = "FreeType failed to start";
        return false;
    }
    int index = 0;
    if (!spec.family.empty()) {
        std::string path;
        if (looks_like_path(spec.family)) path = from_tilde(spec.family);
        else if (!find_font_in(lib_, spec.family, spec.style, &path, &index)) warn("font not found: " + spec.family);
        if (!path.empty()) {
            if (FT_New_Face(lib_, path.c_str(), index, &face_)) {
                face_ = nullptr;
                warn("cannot load font file: " + path);
            } else {
                path_ = path;
            }
        }
    }
    if (!face_) {
        index = 0;
#if BLIT_FONTCONFIG
        // The desktop's own monospace font, if it says; else the system's,
        // as fontconfig is set up to give it, unless that is one of the old
        // print faces (FreeMono, Courier) a bare system falls back to: then
        // the first good coding font installed.
        std::string found;
        std::vector<std::string> names;
#if !defined(__APPLE__)
        std::string desktop;
        const std::string mine = desktop_mono(&desktop);
        if (!mine.empty() && fc_exact(mine, &found, &index) && !FT_New_Face(lib_, found.c_str(), index, &face_)) {
            path_ = found;
            why_ = "the desktop's monospace font (" + desktop + "'s setting)";
        } else {
            face_ = nullptr, index = 0;
        }
#endif
        if (!face_ && fc_match("monospace", "", &found, &index, &names)) {
            bool poor = false;
            for (const std::string& n : names)
                for (const char* bad : {"freemono", "nimbusmonops", "nimbusmonol", "courier", "couriernew", "courier10pitch"})
                    poor = poor || squash(n) == bad;
            if (!poor && !FT_New_Face(lib_, found.c_str(), index, &face_)) path_ = found, why_ = "fontconfig's monospace font";
            else face_ = nullptr, index = 0;
#if !defined(__APPLE__)
            for (const char* good : {"JetBrains Mono", "JetBrainsMono Nerd Font Mono", "JetBrainsMono Nerd Font", "Adwaita Mono", "Cascadia Mono",
                                     "Cascadia Code", "Fira Code", "Source Code Pro", "Hack", "DejaVu Sans Mono", "Noto Sans Mono", "Ubuntu Mono",
                                     "Liberation Mono"}) {
                if (face_) break;
                if (fc_exact(good, &found, &index) && !FT_New_Face(lib_, found.c_str(), index, &face_))
                    path_ = found, why_ = std::string("the first good coding font installed (fontconfig's monospace is ") + (names.empty() ? "?" : names[0]) + ")";
                else face_ = nullptr, index = 0;
            }
#endif
        }
#endif
#if BLIT_FONTCONFIG && !defined(__APPLE__)
        // (The desktop named one that is not installed: said with what was chosen instead.)
        if (face_ && !mine.empty() && !why_.starts_with("the desktop's")) why_ += "; " + desktop + "'s setting, " + mine + ", is not installed";
#endif
        for (const char* p : kDefaultFonts) {
            if (face_) break;
            if (!FT_New_Face(lib_, p, 0, &face_)) {
                path_ = p;
                break;
            }
            face_ = nullptr;
        }
    }
    if (!face_) {
        if (err) *err = "no usable font found; set [font] family in the config, or pass --font";
        return false;
    }
    family_ = face_->family_name ? face_->family_name : "";
    index_ = index;
    px_ = spec.px;
    if (FT_Set_Char_Size(face_, 0, static_cast<FT_F26Dot6>(std::lround(px_ * 64)), 72, 72)) {
        if (err) *err = "font has no scalable outlines: " + path_;
        return false;
    }
    // Small sizes get light (vertical only) hinting; big ones need none.
    load_flags_ = px_ >= 22 ? FT_LOAD_NO_HINTING : FT_LOAD_TARGET_LIGHT;

    const FT_Size_Metrics& m = face_->size->metrics;
    const double asc = m.ascender / 64.0, desc = -m.descender / 64.0, height = m.height / 64.0;
    const double spacing = std::clamp(static_cast<double>(spec.line_height), 0.5, 4.0);
    cell_h_ = std::max(1, static_cast<int>(std::lround(height * spacing)));
    baseline_ = static_cast<int>(std::lround((cell_h_ - (asc + desc)) / 2 + asc));
    cell_w_ = 0;
    if (!FT_Load_Char(face_, 'M', load_flags_)) cell_w_ = static_cast<int>((face_->glyph->advance.x + 32) >> 6);
    if (cell_w_ <= 0) cell_w_ = std::max(1, static_cast<int>(std::lround(px_ * 0.6)));
    if (spec.cell_w26 > 0 && spec.cell_h26 > 0) {  // (the line kept in the middle of the cell asked for)
        const int h = std::max(1, static_cast<int>(std::lround(spec.cell_h26 * px_ / 26)));
        baseline_ += (h - cell_h_) / 2;
        cell_h_ = h;
        cell_w_ = std::max(1, static_cast<int>(std::lround(spec.cell_w26 * px_ / 26)));
    }
    x_height_ = baseline_ / 2;
    if (!FT_Load_Char(face_, 'x', load_flags_)) x_height_ = static_cast<int>((face_->glyph->metrics.horiBearingY + 32) >> 6);
    // The lines under and through text: where the font says, else a
    // twelfth of the cell below the baseline and half the x-height above.
    line_px_ = std::max(1, static_cast<int>(std::lround(cell_h_ / 16.0)));
    int below = std::max(1, (cell_h_ - baseline_) / 3);
    if (FT_IS_SCALABLE(face_) && face_->underline_thickness > 0) {
        line_px_ = std::max(1, static_cast<int>(std::lround(FT_MulFix(face_->underline_thickness, face_->size->metrics.y_scale) / 64.0)));
        below = std::max(1, static_cast<int>(std::lround(-FT_MulFix(face_->underline_position, face_->size->metrics.y_scale) / 64.0)));
    }
    underline_y_ = std::clamp(baseline_ + below - line_px_ / 2, 0, cell_h_ - line_px_);
    strike_y_ = std::clamp(baseline_ - x_height_ / 2 - line_px_ / 2, 0, cell_h_ - line_px_);

    // Atlas: up to 8191 slots, what a cell's slot number can say (below
    // kPict): one screen of distinct wide characters, CJK at a usual size on
    // a 2560-pixel display, fits. The number of slots per row is a power of
    // two so the shader can split a slot number with a shift and a mask.
    shift_ = 6;
    while (shift_ > 4 && (cell_w_ << shift_) > 4096) --shift_;
    cols_ = 1u << shift_;
    u32 rows = std::min<u32>(8192u >> shift_, static_cast<u32>(16384 / cell_h_));
    if (spec.max_slots) rows = std::max<u32>(std::min(rows, spec.max_slots >> shift_), 4);  // (a zoomed split's: a smaller page)
    colour_ok_ = spec.colour;
    atlas_w_ = static_cast<int>(cols_) * cell_w_;
    atlas_h_ = static_cast<int>(rows) * cell_h_;
    slots_ = std::min(cols_ * rows, kPict - 1);
    // The styles' ASCII blocks are set aside when the atlas is big enough to
    // spare them, which it is at any reasonable size.
    first_slot_ = next_slot_ = slots_ >= 2 * kAsciiSlots ? kAsciiSlots : 128;
    used_.assign(static_cast<size_t>(kPict >> shift_), 0);
    // The last rows are colour glyphs' own (colour emoji), and the colour
    // atlas (RGBA) is those rows alone: the shader samples it there.
    colour_rows_ = std::clamp<u32>(rows / 16, 1, 8);
    colour_row0_ = rows - colour_rows_;
    colour_base_ = next_colour_ = colour_row0_ * cols_;
    row_end_ = colour_base_;
    colour_h_ = static_cast<int>(colour_rows_) * cell_h_;
    colour_px_.assign(static_cast<size_t>(atlas_w_) * static_cast<size_t>(colour_h_) * 4, 0);
    // (Nothing to send yet: the renderer clears the texture it makes for
    // these rows. Sending them anyway waited, in the first frame, for all the
    // GPU had been given, the minimap's pictures among it.)
    colour_dirty0_ = colour_h_, colour_dirty1_ = 0;
    pixels_ = static_cast<u8*>(std::calloc(static_cast<size_t>(atlas_w_) * atlas_h_, 1));
    if (!pixels_ || atlas_w_ > 8192 || atlas_h_ > 16384 || slots_ < 256) {
        if (err) *err = "font size out of range";
        return false;
    }
    // Glyph and slice tables hold at most one entry per atlas slot, and are
    // sized so that they never fill up before the atlas does.
    map_.assign(16384, {kEmpty, 0});
    slices_.assign(16384, {kEmptyMark, 0});
    marks_.assign(16384, {kEmptyMark, 0});
    short_runs_.assign(1024, ShortRun{});  // grows, see ligate_run()
    bmp_ = static_cast<u16*>(std::calloc(0x10000, sizeof(u16)));
    if (!bmp_) return false;

    // Shaping is only set up when something asks for it.
    features_ = spec.features;
    want_ligatures_ = spec.ligatures;
    Style& regular = styles_[0];
    regular.face = face_;
    regular.path = path_;
    regular.index = index;
    regular.tried = regular.ready = true;
    if (spec.ligatures || !spec.features.empty()) {
        std::string serr;
        if (regular.shaper.open(path_, static_cast<unsigned>(index), px_, spec.features, spec.ligatures, &serr))
            regular.sh = &regular.shaper;
        warn(serr);
    }

    dirty_y0_ = atlas_h_;
    dirty_y1_ = 0;
    draw_tofu(kTofu, 1);
    tofu_wide_ = first_slot_;  // (the first two slots after the ASCII blocks, kept through every restart)
    first_slot_ = next_slot_ = first_slot_ + 2;
    lru_row0_ = (first_slot_ + cols_ - 1) >> shift_;
    draw_tofu(tofu_wide_, 2);
    setup_ascii(0);
    ligatures_ = std::any_of(joins_, joins_ + 128, [](bool b) { return b; });
    for (u32 s = 1; s < kStyles; ++s)
        if (spec.styles >> s & 1) ensure_style(s);
    return true;
}

// ---------------------------------------------------------------- styles

FT_Face Font::open_face(const std::string& path, int index) {
    FT_Face f;
    if (FT_New_Face(lib_, path.c_str(), index, &f)) return nullptr;
    if (FT_Set_Char_Size(f, 0, static_cast<FT_F26Dot6>(std::lround(px_ * 64)), 72, 72)) {
        FT_Done_Face(f);
        return nullptr;
    }
    return f;
}

// Decides where a style's glyphs come from. In order of preference: a face
// of the family made for it ("Victor Mono Italic"); for bold, the weight axis
// of a variable font; outlines slanted or thickened here.
void Font::open_style(u32 s) {
    Style& st = styles_[s];
    // The regular face's own style, as weight and slant: "Light Italic" is
    // "light", slanted. Italic of that is itself; bold of it is "Bold Italic".
    const std::string main_style = squash(face_->style_name ? face_->style_name : "");
    std::string base = main_style;
    bool base_italic = (face_->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
    for (const std::string_view word : {"italic", "oblique"}) {
        if (const size_t at = base.find(word); at != std::string::npos) {
            base.erase(at, word.size());
            base_italic = true;
        }
    }
    if (base.empty() || base == "book" || base == "roman" || base == "normal") base = "regular";
    const bool base_bold = base.find("bold") != std::string::npos || base == "black" || base == "heavy";
    const bool italic = base_italic || (s & kItalic), bold = (s & kBold) && !base_bold;
    if (italic == base_italic && !bold) {  // the regular face already is that
        st.face = face_;
        st.path = path_;
        st.index = styles_[0].index;
        return;
    }

    const std::string weight = bold ? "bold" : base;
    std::vector<std::string> names;
    if (!italic) names = {weight};
    else if (weight == "regular") names = {"italic", "oblique", "regularitalic", "regularoblique"};
    else names = {weight + "italic", weight + "oblique"};
    if (find_sibling(lib_, path_, squash(family_), main_style, names, &st.path, &st.index)) {
        if ((st.face = open_face(st.path, st.index))) {
            st.own = true;
            return;
        }
    }

    if (!bold) {  // italic with no face for it
        st.face = face_;
        st.path = path_;
        st.index = styles_[0].index;
        st.slant = true;
        st.how = "slanted";
        return;
    }
    // Bold with no face for it: start from the same slant in normal weight.
    if (italic != base_italic) ensure_style(kItalic);
    const Style& from = styles_[italic != base_italic && styles_[kItalic].ready ? kItalic : 0];
    st.path = from.path;
    st.index = from.index;
    st.slant = from.slant;
    st.how = from.how;
    if (FT_Face f = open_face(from.path, from.index)) {
        if (set_bold_weight(lib_, f)) {
            st.face = f;
            st.own = true;
            st.how += st.how.empty() ? "bold weight" : ", bold weight";
            return;
        }
        FT_Done_Face(f);
    }
    st.face = from.face;
    st.embolden = true;
    st.how += st.how.empty() ? "thickened" : ", thickened";
}

// Works out the glyph of each ASCII character in a style, which of them can
// join into ligatures, and draws them into the style's block of slots.
void Font::setup_ascii(u32 s) {
    Style& st = styles_[s];
    for (u32 c = 33; c < 127; ++c) {
        st.base_gid[c] = FT_Get_Char_Index(st.face, c);
        if (st.sh) {
            // Alone, a character still goes through features such as
            // stylistic sets, so its glyph may differ from the plain one.
            const char ch = static_cast<char>(c);
            auto g = st.sh->shape(&ch, 1);
            if (g.size() == 1) st.base_gid[c] = g[0].gid;
        }
    }
    if (st.sh && want_ligatures_) {
        bool* joins = joins_ + s * 128;
        st.sh->contextual_ascii(joins);
        joins[static_cast<unsigned char>(' ')] = false;
    }
    draw_ascii(s);
}

// The style's block of slots drawn (setup_ascii has said which glyphs).
void Font::draw_ascii(u32 s) {
    const Style& st = styles_[s];
    for (u32 c = 33; c < 127; ++c) {
        const u32 slot = c | (s << kStyleShift), gid = st.base_gid[c];
        if (gid && render(st, gid)) {
            put_glyph(st.face, slot, 1, false);
        } else if (s != 0) {
            copy_slot(c, slot);  // not in this style's face: as in regular
        } else {
            u32 gi = 0;
            FT_Face f = gid ? nullptr : face_for(c, &gi);
            if (f) blit_glyph(f, gi, slot, 1, true);
            else draw_tofu(slot, 1);
        }
    }
}

// A character with a line under or through: its glyph in the face's style,
// copied into slots of its own, with the line over them. ASCII too: there is
// no block set aside for these (the space gets the line as well, so that it
// runs on between words).
u32 Font::lookup_lined(u32 cp, u32 s) {
    const u32 key = cp | (s << 21);  // code points end below 1 << 21
    const u32 mask = static_cast<u32>(map_.size()) - 1;
    for (u32 h = hash_u32(key) & mask; map_[h].key != kEmpty; h = (h + 1) & mask)
        if (map_[h].key == key) {
            use(map_[h].slot);
            return map_[h].slot;
        }
    if ((map_used_ + 1) * 2 >= map_.size()) reset_atlas();
    const u32 base_style = s & (kFaces - 1);
    const u32 base = base_style ? lookup_styled(cp, base_style) : glyph(cp);
    if (full_ || colour_mark(base & (kPict - 1))) return base;  // (a colour glyph has no pixels here to copy: without the line)
    const u32 width = base & kWide ? 2 : 1;
    const u32 gen = generation_;
    const u32 slot = alloc_slots(width);
    if (slot == kNoSlot) return base;  // (held, and no room: without the line)
    if (generation_ != gen) {  // (the base went with the rest of the atlas: the frame is made again)
        clear_slot(slot);
        return slot | (base & ~(kPict - 1));
    }
    for (u32 k = 0; k < width; ++k) copy_slot((base & (kPict - 1)) + k, slot + k);
    draw_lines(slot, width, s & ~(kFaces - 1));
    const u32 packed = slot | (base & ~(kPict - 1));
    note_slot(packed, cp, s);  // (for translate: a zoomed split's font draws it again)
    u32 h = hash_u32(key) & mask;
    while (map_[h].key != kEmpty) h = (h + 1) & mask;
    map_[h] = {key, packed};
    ++map_used_;
    return packed;
}

void Font::draw_lines(u32 slot, u32 width, u32 lines) {
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    auto bar = [&](int y0) {
        for (int y = y0; y < y0 + line_px_ && y < cell_h_; ++y)
            std::memset(pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx, 255, static_cast<size_t>(cell_w_) * width);
    };
    if (lines & kUnderline) bar(underline_y_);
    if (lines & kStrike) bar(strike_y_);
    mark_dirty(slot);
}

bool Font::ensure_style(u32 s) {
    if (s == 0) return true;
    if (s >= kStyles || first_slot_ < kAsciiSlots) return false;
    Style& st = styles_[s];
    if (st.tried) return st.ready;
    st.tried = true;
    if (s >= kFaces) {  // a line under or through: the face's glyphs, with the line drawn over them (and no ligatures)
        const u32 base = s & (kFaces - 1);
        if (!ensure_style(base)) return false;
        const Style& from = styles_[base];
        st.face = from.face;
        st.path = from.path;
        st.index = from.index;
        st.slant = from.slant;
        st.embolden = from.embolden;
        st.how = from.how;
        st.sh = nullptr;
        st.ready = true;
        return true;
    }
    open_style(s);
    if (!st.face) return false;
    if (styles_[0].sh) {
        // Shaping is on. Two styles drawn from one font file share a shaper.
        for (Style& other : styles_)
            if (&other != &st && other.ready && other.sh == &other.shaper && other.path == st.path && other.index == st.index)
                st.sh = other.sh;
        std::string ignored;
        if (!st.sh && st.shaper.open(st.path, static_cast<unsigned>(st.index), px_, features_, want_ligatures_, &ignored))
            st.sh = &st.shaper;
    }
    setup_ascii(s);
    st.ready = true;
    return true;
}

std::string Font::style_source(u32 s) const {
    if (s >= kStyles || !styles_[s].ready) return "";
    const Style& st = styles_[s];
    return st.how.empty() ? st.path : st.path + "  (" + st.how + ")";
}

bool Font::take_dirty(int* y0, int* y1) {
    if (dirty_y1_ <= dirty_y0_) return false;
    *y0 = dirty_y0_;
    *y1 = dirty_y1_;
    dirty_y0_ = atlas_h_;
    dirty_y1_ = 0;
    return true;
}

void Font::mark_dirty(u32 slot) {
    int y = static_cast<int>(slot / cols_) * cell_h_;
    dirty_y0_ = std::min(dirty_y0_, y);
    dirty_y1_ = std::max(dirty_y1_, y + cell_h_);
}

// ---------------------------------------------------------------- slots

// Atlas full: start over. Callers notice through generation(). While it is
// held nothing starts over: full() is set, and allocation fails (kNoSlot).
void Font::reset_atlas() {
    if (hold_) {
        full_ = true;
        return;
    }
    std::fill(map_.begin(), map_.end(), Ent{kEmpty, 0});
    std::fill(slices_.begin(), slices_.end(), MarkEnt{kEmptyMark, 0});
    std::fill(marks_.begin(), marks_.end(), MarkEnt{kEmptyMark, 0});
    std::fill(short_runs_.begin(), short_runs_.end(), ShortRun{});
    long_runs_.clear();
    std::memset(bmp_, 0, 0x10000 * sizeof(u16));
    std::fill(slot_cp_.begin(), slot_cp_.end(), 0u);
    map_used_ = slices_used_ = short_used_ = marks_used_ = 0;
    if (colour_used_) {
        colour_.clear();
        std::fill(colour_marks_.begin(), colour_marks_.end(), u8{0});
        std::fill(colour_px_.begin(), colour_px_.end(), u8{0});
        colour_dirty0_ = 0, colour_dirty1_ = colour_h_;
        colour_used_ = 0;
        colour_lowest_ = ~0u;
    }
    sequences_.clear();
    next_slot_ = first_slot_;
    row_end_ = colour_base_;
    free_rows_.clear();
    std::fill(used_.begin(), used_.end(), 0u);
    next_colour_ = colour_base_;
    generation_ = ++g_generation;
}

// The colour glyphs' own rows full (a screen of many emoji): those alone
// start over, and what pointed at them is forgotten. The monochrome glyphs,
// slices and ligatures stay, which starting the whole atlas over would
// draw again (a hitch, and every cache keyed on the generation made again).
void Font::reset_colour() {
    if (hold_) {
        full_ = true;
        return;
    }
    const auto colour = [&](u32 packed) {
        const u32 s = packed & (kPict - 1);
        return s >= colour_base_ && s < slots_;
    };
    for (u32 cp = 128; cp < 0x10000; ++cp)
        if (bmp_[cp] && colour(bmp_[cp])) bmp_[cp] = 0;
    std::vector<Ent> kept;
    kept.reserve(map_used_);
    for (const Ent& e : map_)
        if (e.key != kEmpty && !colour(e.slot)) kept.push_back(e);
    std::fill(map_.begin(), map_.end(), Ent{kEmpty, 0});
    const u32 mask = static_cast<u32>(map_.size()) - 1;
    for (const Ent& e : kept) {
        u32 h = hash_u32(e.key) & mask;
        while (map_[h].key != kEmpty) h = (h + 1) & mask;
        map_[h] = e;
    }
    map_used_ = static_cast<u32>(kept.size());
    std::fill(marks_.begin(), marks_.end(), MarkEnt{kEmptyMark, 0});  // (an emoji's modifier, say)
    marks_used_ = 0;
    colour_.clear();
    std::fill(colour_marks_.begin(), colour_marks_.end(), u8{0});
    std::fill(colour_px_.begin(), colour_px_.end(), u8{0});
    colour_dirty0_ = 0, colour_dirty1_ = colour_h_;
    colour_used_ = 0;
    colour_lowest_ = ~0u;
    sequences_.clear();
    next_colour_ = colour_base_;
    generation_ = ++g_generation;
}

void Font::hold_atlas(bool on) {
    hold_ = on;
    full_ = false;
}

u32 Font::alloc_slots(u32 width) {
    if (full_) return kNoSlot;
    // A wide glyph needs two slots side by side in one atlas row.
    auto align = [&] {
        if (width == 2 && next_slot_ % cols_ == cols_ - 1) ++next_slot_;
    };
    align();
    if (next_slot_ + width > row_end_) {  // (the run used up: past it, another glyph's, or the colour glyphs')
        if (!next_row()) return kNoSlot;
        align();
    }
    const u32 slot = next_slot_;
    next_slot_ += width;
    used_[slot >> shift_] = tick_;
    return slot;
}

// The next run of slots: a row let go, or rows let go now, or, where none
// can be, the whole atlas (false: held, and full).
bool Font::next_row() {
    if (free_rows_.empty() && !evict()) {
        reset_atlas();
        return !full_;
    }
    const u32 r = free_rows_.back();
    free_rows_.pop_back();
    next_slot_ = r << shift_;
    row_end_ = next_slot_ + cols_;
    return true;
}

// The oldest quarter of the rows (of those that can be let go), none used
// in this frame, let go: every glyph, slice and mark in them forgotten, and
// what was shaped with them shaped again. False when there are none such:
// all were used in this frame (the screen needs about the whole atlas), or
// no frame has begun, or the frame's last try holds the atlas and it has
// not let go of anything in this frame (cells kept from an earlier frame
// may have slots of rows it has not been asked for again).
bool Font::evict() {
    if (hold_ && generation_ == tick_gen_) return false;
    const u32 row1 = colour_row0_;
    if (lru_row0_ >= row1) return false;
    std::vector<u32> old;
    for (u32 r = lru_row0_; r < row1; ++r)
        if (used_[r] < tick_) old.push_back(r);
    if (old.empty()) return false;
    const size_t n = std::min<size_t>(old.size(), std::max<u32>(1, (row1 - lru_row0_) / 4));
    std::ranges::partial_sort(old, old.begin() + static_cast<std::ptrdiff_t>(n), [&](u32 a, u32 b) { return used_[a] < used_[b] || (used_[a] == used_[b] && a < b); });
    old.resize(n);
    std::vector<u8> dead(used_.size(), 0);
    for (const u32 r : old) {
        dead[r] = 1;
        used_[r] = 0;
        std::fill_n(slot_cp_.begin() + static_cast<std::ptrdiff_t>(r << shift_), cols_, 0u);
    }
    const auto gone = [&](u64 packed) { return dead[(packed & (kPict - 1)) >> shift_] != 0; };
    for (u32 cp = 128; cp < 0x10000; ++cp)
        if (bmp_[cp] && gone(bmp_[cp])) bmp_[cp] = 0;
    // The tables keep their entries in other rows, placed again.
    std::vector<Ent> kept;
    kept.reserve(map_used_);
    for (const Ent& e : map_)
        if (e.key != kEmpty && !gone(e.slot)) kept.push_back(e);
    std::fill(map_.begin(), map_.end(), Ent{kEmpty, 0});
    u32 mask = static_cast<u32>(map_.size()) - 1;
    for (const Ent& e : kept) {
        u32 h = hash_u32(e.key) & mask;
        while (map_[h].key != kEmpty) h = (h + 1) & mask;
        map_[h] = e;
    }
    map_used_ = static_cast<u32>(kept.size());
    auto refill = [&](std::vector<MarkEnt>& table, u32* used, auto&& keep) {
        std::vector<MarkEnt> live;
        live.reserve(*used);
        for (const MarkEnt& e : table)
            if (e.key != kEmptyMark && keep(e)) live.push_back(e);
        std::fill(table.begin(), table.end(), MarkEnt{kEmptyMark, 0});
        const u32 m = static_cast<u32>(table.size()) - 1;
        for (const MarkEnt& e : live) {
            u32 h = hash_u64(e.key) & m;
            while (table[h].key != kEmptyMark) h = (h + 1) & m;
            table[h] = e;
        }
        *used = static_cast<u32>(live.size());
    };
    refill(marks_, &marks_used_, [&](const MarkEnt& e) { return !gone(e.slot) && !gone(e.key); });  // (a mark over a glyph let go: its base slot is another's now)
    refill(slices_, &slices_used_, [&](const MarkEnt& e) { return !gone(e.slot); });
    // (Runs are shaped again, which finds the slices kept: cheaper than
    // looking through each for a slot let go.)
    std::fill(short_runs_.begin(), short_runs_.end(), ShortRun{});
    short_used_ = 0;
    long_runs_.clear();
    free_rows_.assign(old.rbegin(), old.rend());  // (taken from the back: the oldest first)
    ++evictions_;
    generation_ = ++g_generation;
    return true;
}

// Slots of the colour glyphs' own rows (see colour_base()).
u32 Font::alloc_colour(u32 width) {
    if (full_) return kNoSlot;
    auto align = [&] {
        if (width == 2 && next_colour_ % cols_ == cols_ - 1) ++next_colour_;
    };
    align();
    if (next_colour_ + width > slots_) {
        reset_colour();
        if (full_) return kNoSlot;
        align();
    }
    const u32 slot = next_colour_;
    next_colour_ += width;
    return slot;
}

// A colour picture (cells wide, premultiplied RGBA) into its slots of the
// colour atlas, each cell's part in its slot's place.
void Font::put_colour(u32 slot, u32 width, const std::vector<u8>& rgba) {
    const int w = cell_w_ * static_cast<int>(width);
    for (u32 k = 0; k < width; ++k) {
        const u32 s = slot + k;
        const int x = static_cast<int>(s % cols_) * cell_w_, y = static_cast<int>(s / cols_ - colour_row0_) * cell_h_;
        if (y < 0 || y + cell_h_ > colour_h_) continue;
        for (int r = 0; r < cell_h_; ++r)
            std::memcpy(&colour_px_[(static_cast<size_t>(y + r) * static_cast<size_t>(atlas_w_) + static_cast<size_t>(x)) * 4],
                        &rgba[(static_cast<size_t>(r) * static_cast<size_t>(w) + static_cast<size_t>(k) * static_cast<size_t>(cell_w_)) * 4], static_cast<size_t>(cell_w_) * 4);
        colour_dirty0_ = std::min(colour_dirty0_, y);
        colour_dirty1_ = std::max(colour_dirty1_, y + cell_h_);
        colour_marks_[s & 0xFFFF] = static_cast<u8>(k + 1);
    }
}

bool Font::take_colour_dirty(int* y0, int* y1) {
    if (colour_dirty1_ <= colour_dirty0_) return false;
    *y0 = colour_dirty0_;
    *y1 = colour_dirty1_;
    colour_dirty0_ = colour_h_;
    colour_dirty1_ = 0;
    return true;
}

u32 Font::lookup(u32 cp) {
    const u32 width = cp_width(cp);
    const u32 mask = static_cast<u32>(map_.size()) - 1;
    if (cp >= 0x10000) {
        for (u32 h = hash_u32(cp) & mask; map_[h].key != kEmpty; h = (h + 1) & mask)
            if (map_[h].key == cp) {
                use(map_[h].slot);
                return map_[h].slot;
            }
        if (map_used_ * 2 >= map_.size()) reset_atlas();
    }
    // Drawn in colour, or from a font: decided first, for a colour glyph's
    // slots are its own rows'. An emoji past U+1F000 is drawn in colour,
    // before any font has a plain one; another pictograph (a heart, an
    // aeroplane) is text unless only a colour font has it.
    const bool colour_first = width > 0 && cp >= 0x1F000 && cp_pictographic(cp);
    std::vector<u8> rgba;
    bool colour = colour_ok_ && colour_first && colour_pixels(cp, cell_w_ * static_cast<int>(width), cell_h_, &rgba);
    u32 gi = 0;
    FT_Face f = colour ? nullptr : face_for(cp, &gi);
    if (colour_ok_ && !colour && !f && width && !colour_first && cp_pictographic(cp)) colour = colour_pixels(cp, cell_w_ * static_cast<int>(width), cell_h_, &rgba);
    // A character of no width still gets a cell's slot, for where it is
    // shown on its own; in the text it is drawn over the cell before it.
    const u32 slot = colour ? alloc_colour(width) : alloc_slots(std::max(width, 1u));
    if (slot == kNoSlot) return width == 2 ? tofu_wide_ | kWide : kTofu;  // (held, and no room: a box, not kept)
    if (colour) f = nullptr;
    const u32 packed = slot | (width == 2 ? kWide : 0) | (width == 0 || cp_regional(cp) ? kJoin : 0) | (cp_pictographic(cp) ? kPict : 0);
    if (width > 0) note_slot(packed, cp, 0);
    if (cp < 0x10000) {
        bmp_[cp] = static_cast<u16>(packed);
    } else {
        u32 h = hash_u32(cp) & mask;
        while (map_[h].key != kEmpty) h = (h + 1) & mask;
        map_[h] = {cp, packed};
        ++map_used_;
    }
    if (colour) {
        colour_glyph(slot, width, rgba);
        return packed;
    }
    if (width == 1 && draw_box(cp, slot)) return packed;  // (lines and blocks that meet the next cell's)
    if (f) blit_glyph(f, gi, slot, std::max(width, 1u), f != face_ || width == 0);
    else if (width) draw_tofu(slot, width);
    else clear_slot(slot);  // (a joiner, a selector: nothing to see)
    return packed;
}

// A colour font's picture of a character, the size of its cells together,
// in its slots of the colour atlas (the text shader draws it from there).
void Font::colour_glyph(u32 slot, u32 width, const std::vector<u8>& rgba) {
    put_colour(slot, width, rgba);
    Colour c;
    c.cells = width;
    c.w = cell_w_ * static_cast<int>(width);
    c.h = cell_h_;
    colour_lowest_ = std::min(colour_lowest_, slot);
    colour_[slot] = c;
    ++colour_used_;
}

u32 Font::sequence_glyph(const u32* cps, size_t n) {
    std::u32string key(reinterpret_cast<const char32_t*>(cps), n);
    if (const auto it = sequences_.find(key); it != sequences_.end()) return it->second;
    u32 out = 0;
    if (!colour_ok_) return sequences_[key] = 0;
    Colour c;
    c.cells = 2;
    c.w = cell_w_ * 2;
    c.h = cell_h_;
    std::vector<u8> rgba;
    if (c.w > 0 && c.h > 0 && sequence_pixels(cps, n, c.w, c.h, &rgba)) {
        const u32 slot = alloc_colour(2);
        if (slot != kNoSlot) {
            colour_glyph(slot, 2, rgba);
            note_slot(slot | kWide, cps[0], 0);  // (a font with no colour glyphs has the sequence's first)
            out = slot;
        }
    }
    sequences_.emplace(std::move(key), out);
    return out;
}

#if defined(__APPLE__)
bool Font::colour_pixels(u32 cp, int w, int h, std::vector<u8>* out) {
    out->assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
    return blit_emoji_rgba(cp, w, h, out->data());  // (Apple Color Emoji: emoji_mac.m)
}

bool Font::sequence_pixels(const u32* cps, size_t n, int w, int h, std::vector<u8>* out) {
    out->assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
    return blit_emoji_seq_rgba(cps, n, w, h, out->data());
}
#else
// The colour font fontconfig names for emoji (Noto Color Emoji, mostly):
// its glyph as FreeType gives it, a colour bitmap of a size of its own,
// made as large as fits the box with a little room, in the middle of it.
bool Font::colour_pixels(u32 cp, int w, int h, std::vector<u8>* out) {
#if BLIT_FONTCONFIG
    if (!colour_tried_) {
        colour_tried_ = true;
        fc_ready();
        if (FcPattern* want = FcNameParse(reinterpret_cast<const FcChar8*>("emoji:color=true"))) {
            FcConfigSubstitute(nullptr, want, FcMatchPattern);
            FcDefaultSubstitute(want);
            FcResult result;
            FcPattern* got = FcFontMatch(nullptr, want, &result);
            FcChar8* file = nullptr;
            FcBool colour = FcFalse;
            int index = 0;
            if (got && FcPatternGetString(got, FC_FILE, 0, &file) == FcResultMatch && FcPatternGetBool(got, FC_COLOR, 0, &colour) == FcResultMatch && colour) {
                FcPatternGetInteger(got, FC_INDEX, 0, &index);
                FT_Face face = nullptr;
                if (!FT_New_Face(lib_, reinterpret_cast<const char*>(file), index, &face)) {
                    bool sized = false;
                    if (face->num_fixed_sizes > 0) {  // (a bitmap font: its largest size, made smaller here)
                        int best = 0;
                        for (int i = 1; i < face->num_fixed_sizes; ++i)
                            if (face->available_sizes[i].height > face->available_sizes[best].height) best = i;
                        sized = !FT_Select_Size(face, best);
                    } else {
                        sized = !FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(std::max(h, 8)));
                    }
                    if (sized && FT_HAS_COLOR(face)) {
                        colour_face_ = face;
                        colour_path_ = reinterpret_cast<const char*>(file);
                        colour_index_ = index;
                    } else {
                        FT_Done_Face(face);
                    }
                }
            }
            if (got) FcPatternDestroy(got);
            FcPatternDestroy(want);
        }
    }
#endif
    if (!colour_face_) return false;
    return colour_glyph_pixels(FT_Get_Char_Index(colour_face_, cp), w, h, out);
}

// The colour font's glyph `gi`, as large as fits the box with a little
// room, in the middle of it.
bool Font::colour_glyph_pixels(u32 gi, int w, int h, std::vector<u8>* out) {
    if (!gi || FT_Load_Glyph(colour_face_, gi, FT_LOAD_COLOR | FT_LOAD_RENDER)) return false;
    const FT_Bitmap& bm = colour_face_->glyph->bitmap;
    if (bm.pixel_mode != FT_PIXEL_MODE_BGRA || !bm.width || !bm.rows) return false;
    const double k = std::min(w * 0.94 / bm.width, h * 0.94 / bm.rows);
    const int tw = std::max(1, static_cast<int>(bm.width * k)), th = std::max(1, static_cast<int>(bm.rows * k));
    const int x0 = (w - tw) / 2, y0 = (h - th) / 2;
    out->assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
    // Each pixel the average of what it covers of the bitmap (premultiplied
    // BGRA there, premultiplied RGBA here).
    for (int y = 0; y < th; ++y) {
        const int sy0 = static_cast<int>(y / k), sy1 = std::max(sy0 + 1, std::min(static_cast<int>(bm.rows), static_cast<int>((y + 1) / k)));
        for (int x = 0; x < tw; ++x) {
            const int sx0 = static_cast<int>(x / k), sx1 = std::max(sx0 + 1, std::min(static_cast<int>(bm.width), static_cast<int>((x + 1) / k)));
            u32 sum[4] = {}, n = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const u8* row = bm.buffer + static_cast<ptrdiff_t>(sy) * bm.pitch;
                for (int sx = sx0; sx < sx1; ++sx, ++n)
                    for (int c = 0; c < 4; ++c) sum[c] += row[sx * 4 + c];
            }
            if (!n) continue;
            u8* px = out->data() + (static_cast<size_t>(y0 + y) * static_cast<size_t>(w) + static_cast<size_t>(x0 + x)) * 4;
            px[0] = static_cast<u8>(sum[2] / n), px[1] = static_cast<u8>(sum[1] / n), px[2] = static_cast<u8>(sum[0] / n), px[3] = static_cast<u8>(sum[3] / n);
        }
    }
    return true;
}

// A sequence shaped in the colour font (HarfBuzz): one glyph, drawn as a
// character's is; more, and the font has no one picture of it.
bool Font::sequence_pixels(const u32* cps, size_t n, int w, int h, std::vector<u8>* out) {
    std::vector<u8> probe;
    if (!colour_face_ && !colour_pixels(cps[0], w, h, &probe)) return false;  // (the colour font found)
    if (!colour_face_ || colour_path_.empty()) return false;
    if (!colour_shaper_) {
        colour_shaper_ = std::make_unique<Shaper>();
        std::string err;
        colour_shaper_->open(colour_path_, static_cast<unsigned>(colour_index_), static_cast<float>(h), {}, true, &err);
    }
    if (!colour_shaper_->ok()) return false;
    std::string utf8;
    for (size_t i = 0; i < n; ++i) append_utf8(&utf8, cps[i]);
    const std::span<const ShapedGlyph> g = colour_shaper_->shape(utf8.data(), static_cast<u32>(utf8.size()));
    return g.size() == 1 && colour_glyph_pixels(g[0].gid, w, h, out);
}
#endif

u32 Font::lookup_styled(u32 cp, u32 s) {
    if (s >= kStyles || !styles_[s].ready) return glyph(cp);
    if (s >= kFaces) return lookup_lined(cp, s);
    Style& st = styles_[s];
    const u32 key = cp | (s << 21);  // code points end below 1 << 21
    u32 mask = static_cast<u32>(map_.size()) - 1;
    for (u32 h = hash_u32(key) & mask; map_[h].key != kEmpty; h = (h + 1) & mask)
        if (map_[h].key == key) {
            use(map_[h].slot);
            return map_[h].slot;
        }
    if ((map_used_ + 1) * 2 >= map_.size()) reset_atlas();
    if (full_) return glyph(cp);  // (held, and no room: as the regular face has it, or a box)

    u32 packed;
    if (const u32 gid = draws_box(cp) ? 0 : FT_Get_Char_Index(st.face, cp)) {
        const u32 width = std::max(cp_width(cp), 1u), slot = alloc_slots(width);
        if (slot == kNoSlot) return width == 2 ? tofu_wide_ | kWide : kTofu;
        packed = slot | (width == 2 ? kWide : 0);
        note_slot(packed, cp, s);
        if (render(st, gid)) put_glyph(st.face, slot, width, false);
        else draw_tofu(slot, width);
    } else {
        packed = glyph(cp);  // the style's face lacks it: the regular glyph
    }
    // (Either branch may have restarted the atlas; the entry goes in after.)
    u32 h = hash_u32(key) & mask;
    while (map_[h].key != kEmpty) h = (h + 1) & mask;
    map_[h] = {key, packed};
    ++map_used_;
    return packed;
}

u32 Font::mark(u32 base, u32 cp, u32 half) {
    base &= 0xFFFF;
    const u64 key = base | static_cast<u64>(half) << 16 | static_cast<u64>(cp) << 18;
    const u32 mask = static_cast<u32>(marks_.size()) - 1;
    for (u32 h = hash_u64(key) & mask; marks_[h].key != kEmptyMark; h = (h + 1) & mask)
        if (marks_[h].key == key) {
            use(marks_[h].slot);
            return marks_[h].slot;
        }
    if (marks_used_ * 2 >= marks_.size()) {
        reset_atlas();
        return base;  // (the slot asked about is gone with the rest; the frame is made again)
    }
    const u32 gen = generation_;
    const u32 slot = compose_mark(base, cp, half);
    if (generation_ != gen) return slot;  // the atlas restarted while it was drawn: not kept
    u32 h = hash_u64(key) & mask;
    while (marks_[h].key != kEmptyMark) h = (h + 1) & mask;
    marks_[h] = {key, slot};
    ++marks_used_;
    return slot;
}

// Draws a mark over a copy of the cell it sits on. Most monospace fonts
// draw a mark in a cell of its own, where it would sit over a letter in
// that cell (a horn to the right, an acute a little to the right of the
// middle); that is kept. One placed some other way (with no advance,
// hanging back over the cell before, or from another font) is put in the
// middle. A mark above the letters that would run into its letter (an
// accent on a capital, a second accent over the first) goes up until it
// clears it, as far as the cell allows.
u32 Font::compose_mark(u32 base, u32 cp, u32 half) {
    if (cp == kMarkBar || cp == kMarkUnderline) {  // (a cursor's shape: full ink, over a copy of the cell)
        const u32 gen = generation_;
        const u32 slot = alloc_slots(1);
        if (slot == kNoSlot) return base;
        if (generation_ != gen) {
            clear_slot(slot);
            return slot;
        }
        copy_slot(base, slot);
        const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
        const int bar = std::max(1, cell_w_ / 8), line = std::max(1, cell_h_ / 12);
        for (int y = 0; y < cell_h_; ++y) {
            u8* row = pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx;
            for (int x = 0; x < cell_w_; ++x)
                if (cp == kMarkBar ? x < bar : y >= cell_h_ - line) row[x] = 255;
        }
        mark_dirty(slot);
        return slot;
    }
    if (!cp_extends(cp) || cp == 0x200C || cp == 0x200D || cp - 0xFE00 < 16 || cp - 0x1F3FB < 5 || cp - 0xE0000 < 0x1000) return base;  // (nothing to see)
    if (colour_mark(base & (kPict - 1))) return base;  // (over a colour glyph, which has no pixels here to copy: without the mark)
    u32 gi = 0;
    FT_Face f = face_for(cp, &gi);
    if (!f || FT_Load_Glyph(f, gi, load_flags_ | FT_LOAD_RENDER) || f->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) return base;
    const FT_Bitmap& bm = f->glyph->bitmap;
    const int w = static_cast<int>(bm.width), rows = static_cast<int>(bm.rows);
    if (w == 0 || rows == 0) return base;
    const int left = f->glyph->bitmap_left, top = f->glyph->bitmap_top;
    const int advance = static_cast<int>((f->glyph->advance.x + 32) >> 6);

    const u32 gen = generation_;
    const u32 slot = alloc_slots(1);
    if (slot == kNoSlot) return base;  // (held, and no room: the letter without its mark)
    if (generation_ != gen) {  // (the base went with the rest of the atlas)
        clear_slot(slot);
        return slot;
    }
    copy_slot(base, slot);
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;

    // Where the mark goes across the character (two cells for a wide one),
    // and which part of that this cell is.
    const int span = half ? 2 * cell_w_ : cell_w_;
    const bool own_cell = f == face_ && advance > 0 && left >= 0 && left + w <= advance;
    const int x0 = own_cell ? left + (span - cell_w_) / 2 : (span - w) / 2;
    const int from = half == 2 ? cell_w_ : 0;
    int y0 = baseline_ - top;
    if (half == 0 && top - rows >= x_height_ - 1) {
        int ink = cell_h_;  // the first row of the letter's ink
        for (int y = 0; y < cell_h_ && ink == cell_h_; ++y) {
            const u8* row = pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx;
            for (int x = 0; x < cell_w_; ++x)
                if (row[x] >= 64) {
                    ink = y;
                    break;
                }
        }
        const int gap = std::max(1, cell_h_ / 24);
        if (y0 + rows + gap > ink) y0 -= std::min(y0 + rows + gap - ink, std::max(0, y0));
    }
    for (int y = 0; y < rows; ++y) {
        const int dy = y0 + y;
        if (dy < 0 || dy >= cell_h_) continue;
        const u8* src = bm.buffer + static_cast<ptrdiff_t>(y) * bm.pitch;
        u8* dst = pixels_ + static_cast<size_t>(sy + dy) * atlas_w_ + sx;
        for (int x = 0; x < w; ++x) {
            const int dx = x0 + x - from;
            if (dx >= 0 && dx < cell_w_) dst[dx] = std::max(dst[dx], gamma_lut_[src[x]]);
        }
    }
    mark_dirty(slot);
    return slot;
}

// What draw_box() draws, the same in every style: lines and blocks (U+2500 to
// U+259F), braille, the powerline shapes and the sextants.
bool Font::draws_box(u32 cp) { return (cp >= 0x2500 && cp <= 0x259F) || (cp >= 0x2800 && cp <= 0x28FF) || (cp >= 0xE0B0 && cp <= 0xE0B7) || (cp >= 0x1FB00 && cp <= 0x1FB3B); }

bool Font::has(u32 cp) const { return FT_Get_Char_Index(face_, cp) != 0; }

bool Font::can_draw(u32 cp) {
    u32 gi = 0;
    return face_for(cp, &gi) != nullptr;
}

u32 Font::icon(u32 id) {
    const u32 key = 0x7F000000u | id;  // above every character and style
    u32 mask = static_cast<u32>(map_.size()) - 1;
    for (u32 h = hash_u32(key) & mask; map_[h].key != kEmpty; h = (h + 1) & mask)
        if (map_[h].key == key) {
            use(map_[h].slot);
            return map_[h].slot;
        }
    if ((map_used_ + 1) * 2 >= map_.size()) reset_atlas();
    const u32 slot = alloc_slots(2);
    if (slot == kNoSlot) return tofu_wide_;
    draw_icon(id, slot);
    u32 h = hash_u32(key) & mask;
    while (map_[h].key != kEmpty) h = (h + 1) & mask;
    map_[h] = {key, slot};
    ++map_used_;
    return slot;
}

u32 Font::icon_at(u32 slot, bool* right) const {
    const u32 mask = static_cast<u32>(map_.size()) - 1;
    for (u32 id = 0; id < kIconCount; ++id) {
        const u32 key = 0x7F000000u | id;
        for (u32 h = hash_u32(key) & mask; map_[h].key != kEmpty; h = (h + 1) & mask)
            if (map_[h].key == key) {
                if (map_[h].slot == slot || map_[h].slot + 1 == slot) {
                    *right = map_[h].slot != slot;
                    return id;
                }
                break;
            }
    }
    return kIconCount;
}

u32 Font::translate(const Font& from, u32 cell) {
    const u32 slot = cell & (kPict - 1), rest = cell & ~0xFFFFu;  // (what glyph() says beside the slot may be there still)
    if (slot < 128 || slot == kTofu || &from == this) return cell;  // (ASCII: its own slot in every font)
    if (slot < kAsciiSlots && from.first_slot_ >= kAsciiSlots) {  // (a style's ASCII block)
        const u32 style = slot >> kStyleShift;
        return rest | (has_style(style) ? slot : (slot & 127));
    }
    const u32 c = from.slot_char(slot);
    if (!c) {  // (an icon of blit's own: this font's drawing of it)
        bool right = false;
        const u32 id = from.icon_at(slot, &right);
        if (id == kIconCount) {  // (a mark over another cell: that one's glyph here, and the mark over it)
            for (const MarkEnt& e : from.marks_)
                if (e.key != kEmptyMark && e.slot == slot && (e.key & (kPict - 1)) != slot)
                    return rest | mark(translate(from, static_cast<u32>(e.key & (kPict - 1))), static_cast<u32>(e.key >> 18), static_cast<u32>(e.key >> 16) & 3);
            return rest;
        }
        return rest | (icon(id) + (right ? 1 : 0));
    }
    const u32 cp = c & 0x1FFFFF;
    u32 style = (c >> 21) & (kStyles - 1);
    if (style >= kFaces && !ensure_style(style)) style = 0;
    const u32 g = glyph(cp, style) & 0x1FFF;
    return rest | ((c & kRightHalf) ? g + 1 : g);
}

// Icons are solid shapes with pieces cut out, described as "is this point
// inside" over a unit square and sampled sixteen times per pixel.
void Font::draw_icon(u32 id, u32 slot) {
    const int w = 2 * cell_w_, h = cell_h_;
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    for (int y = 0; y < h; ++y) std::memset(pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx, 0, static_cast<size_t>(w));
    // A square about as tall as a capital letter and a half, sitting just
    // below the baseline.
    // (One of one cell: beside the digits, as wide as they are.)
    const bool one = id == kIconBug;
    const int side = std::max(4, std::min(one ? cell_w_ - 1 : w - 2, static_cast<int>(std::lround(h * 0.60))));
    const int x0 = ((one ? cell_w_ : w) - side) / 2;
    const int y0 = std::clamp(one ? baseline_ - static_cast<int>(std::lround(h * 0.29)) - side / 2 : baseline_ - static_cast<int>(std::lround(side * 0.86)), 0, h - side);

    auto rect = [](float u, float v, float a, float b, float c, float d) { return u >= a && u < c && v >= b && v < d; };
    auto disc = [](float u, float v, float cx, float cy, float r) { return (u - cx) * (u - cx) + (v - cy) * (v - cy) < r * r; };
    auto near = [](float u, float v, float ax, float ay, float bx, float by, float t) {  // within t of a line segment
        const float dx = bx - ax, dy = by - ay;
        const float k = std::clamp(((u - ax) * dx + (v - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        const float px = ax + k * dx - u, py = ay + k * dy - v;
        return px * px + py * py < t * t;
    };
    auto page = [&](float u, float v) {  // a sheet with its corner folded
        return rect(u, v, 0.18f, 0.06f, 0.82f, 0.94f) && !(u > 0.58f && v < 0.30f && u - 0.58f > v - 0.06f);
    };
    auto inside = [&](float u, float v) {
        switch (id) {
            case kIconFolder: return rect(u, v, 0.06f, 0.18f, 0.44f, 0.34f) || rect(u, v, 0.06f, 0.30f, 0.94f, 0.84f);
            case kIconFolderOpen:
                return rect(u, v, 0.06f, 0.18f, 0.44f, 0.34f) || (rect(u, v, 0.06f, 0.30f, 0.94f, 0.84f) && !rect(u, v, 0.14f, 0.38f, 0.86f, 0.50f));
            case kIconText:
                return page(u, v) && !(rect(u, v, 0.30f, 0.40f, 0.70f, 0.47f) || rect(u, v, 0.30f, 0.55f, 0.70f, 0.62f) ||
                                       rect(u, v, 0.30f, 0.70f, 0.58f, 0.77f));
            case kIconCode:
                return page(u, v) && !(near(u, v, 0.44f, 0.46f, 0.32f, 0.60f, 0.036f) || near(u, v, 0.32f, 0.60f, 0.44f, 0.74f, 0.036f) ||
                                       near(u, v, 0.56f, 0.46f, 0.68f, 0.60f, 0.036f) || near(u, v, 0.68f, 0.60f, 0.56f, 0.74f, 0.036f));
            case kIconData:
                return page(u, v) && !(rect(u, v, 0.30f, 0.42f, 0.44f, 0.56f) || rect(u, v, 0.56f, 0.42f, 0.70f, 0.56f) ||
                                       rect(u, v, 0.30f, 0.66f, 0.44f, 0.80f) || rect(u, v, 0.56f, 0.66f, 0.70f, 0.80f));
            case kIconImage:
                return rect(u, v, 0.08f, 0.16f, 0.92f, 0.84f) && !disc(u, v, 0.30f, 0.36f, 0.09f) &&
                       !(v < 0.76f && v > 0.46f + std::fabs(u - 0.54f) * 0.95f);
            case kIconArchive:
                return page(u, v) && !(rect(u, v, 0.45f, 0.36f, 0.55f, 0.45f) || rect(u, v, 0.45f, 0.52f, 0.55f, 0.61f) ||
                                       rect(u, v, 0.45f, 0.68f, 0.55f, 0.77f));
            case kIconBinary: return disc(u, v, 0.5f, 0.5f, 0.42f) && !disc(u, v, 0.5f, 0.5f, 0.17f);
            case kIconBug: {  // (a body, a head, three legs and a feeler a side)
                const float s = std::min(u, 1 - u), x = (u - 0.5f) / 0.23f, y = (v - 0.62f) / 0.32f;
                return x * x + y * y < 1 || disc(u, v, 0.5f, 0.25f, 0.15f) || near(s, v, 0.30f, 0.52f, 0.07f, 0.38f, 0.05f) || near(s, v, 0.28f, 0.66f, 0.05f, 0.66f, 0.05f) ||
                       near(s, v, 0.30f, 0.80f, 0.08f, 0.94f, 0.05f) || near(s, v, 0.42f, 0.16f, 0.30f, 0.05f, 0.045f);
            }
            default: return page(u, v);
        }
    };
    for (int y = 0; y < side; ++y) {
        u8* row = pixels_ + static_cast<size_t>(sy + y0 + y) * atlas_w_ + sx + x0;
        for (int x = 0; x < side; ++x) {
            int hits = 0;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                    hits += inside((static_cast<float>(x) + (static_cast<float>(i) + 0.5f) / 4) / static_cast<float>(side),
                                   (static_cast<float>(y) + (static_cast<float>(j) + 0.5f) / 4) / static_cast<float>(side));
            row[x] = static_cast<u8>(hits * 255 / 16);
        }
    }
    mark_dirty(slot);
    mark_dirty(slot + 1);
}

FT_Face Font::face_for(u32 cp, u32* gi) {
    *gi = FT_Get_Char_Index(face_, cp);
    if (*gi) return face_;
    if (!fallbacks_loaded_) {
        fallbacks_loaded_ = true;
        for (const char* p : kFallbackFonts) {
            FT_Face f;
            if (FT_New_Face(lib_, p, 0, &f)) continue;
            if (FT_Set_Char_Size(f, 0, static_cast<FT_F26Dot6>(std::lround(px_ * 64)), 72, 72)) {
                FT_Done_Face(f);
                continue;
            }
            fallbacks_.push_back(f);
        }
    }
#if defined(__APPLE__)
    // CoreText's choice before the fixed list: by the languages the user
    // prefers (a Japanese design for Japanese, where the list's is Chinese),
    // and any script macOS has a font for.
    for (const auto& [key, f] : chosen_) {
        *gi = FT_Get_Char_Index(f, cp);
        if (*gi) return f;
    }
    if (FT_Face f = fallback_for(cp)) {
        *gi = FT_Get_Char_Index(f, cp);
        if (*gi) return f;
    }
#endif
    for (FT_Face f : fallbacks_) {
        *gi = FT_Get_Char_Index(f, cp);
        if (*gi) return f;
    }
#if BLIT_FONTCONFIG
    if (FT_Face f = fallback_for(cp)) {
        *gi = FT_Get_Char_Index(f, cp);
        if (*gi) return f;
    }
#endif
    // The private use area: a prompt's icons (Nerd Fonts', Powerline's).
    // No system font has them, so an installed Nerd Font is looked for,
    // once, by its file's name: the symbols-only one first, a Mono one
    // (one cell wide) before the rest. The best of them is kept whether or
    // not it has this one character (a prompt's first icon may be one no
    // Nerd Font has: the others it shows are looked for in it all the same).
    if (!nerd_tried_ && ((cp >= 0xE000 && cp <= 0xF8FF) || (cp >= 0xF0000 && cp <= 0xFFFFD))) {
        nerd_tried_ = true;
        struct File {
            std::string path;
            int rank;
        };
        std::vector<File> found;
        const auto consider = [&](const std::string& full, const std::string& file) {
            const std::string name = squash(file);
            if (name.find("nerdfont") == std::string::npos && name.find("nfm") == std::string::npos) return;
            if (!name.ends_with("ttf") && !name.ends_with("otf")) return;
            const int rank = (name.find("symbols") != std::string::npos ? 0 : 4) + (name.find("mono") != std::string::npos || name.find("nfm") != std::string::npos ? 0 : 2) +
                             (name.find("regular") != std::string::npos ? 0 : 1);
            found.push_back({full, rank});
        };
#if BLIT_FONTCONFIG
        // (fontconfig's list of them, from its cache, rather than every font folder walked on the main thread)
        for (const std::string& full : installed_files()) consider(full, full.substr(full.find_last_of('/') + 1));
#else
        for (const std::string& dir : font_dirs()) walk_files(dir, consider);
#endif
        std::ranges::stable_sort(found, {}, &File::rank);
        for (const File& file : found) {
            FT_Face f;
            if (FT_New_Face(lib_, file.path.c_str(), 0, &f)) continue;
            if (!FT_IS_SCALABLE(f) || FT_Set_Char_Size(f, 0, static_cast<FT_F26Dot6>(std::lround(px_ * 64)), 72, 72)) {
                FT_Done_Face(f);
                continue;
            }
            fallbacks_.push_back(f);
            *gi = FT_Get_Char_Index(f, cp);
            return *gi ? f : nullptr;
        }
    }
    return nullptr;
}

#if BLIT_FONTCONFIG
// A font fontconfig knows that has a character none of the faces loaded so
// far has. Each character is asked about once (the answer, if there is one,
// is then among the fallbacks).
FT_Face Font::fallback_for(u32 cp) {
    if (!asked_.insert(cp).second) return nullptr;
    for (const FontFile& file : font_fallbacks_for(cp)) {
        FT_Face face;
        if (FT_New_Face(lib_, file.path.c_str(), file.index, &face)) continue;
        if (!FT_IS_SCALABLE(face) || FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(std::lround(px_ * 64)), 72, 72) || !FT_Get_Char_Index(face, cp)) {
            FT_Done_Face(face);
            continue;
        }
        fallbacks_.push_back(face);
        return face;
    }
    return nullptr;
}
#elif defined(__APPLE__)
// The font CoreText would draw a character with that none of the faces
// loaded so far has (its cascade for the languages the user prefers: a
// Japanese one for Japanese text), opened with FreeType; in a collection,
// the face CoreText named. Each character is asked about once.
FT_Face Font::fallback_for(u32 cp) {
    if (!asked_.insert(cp).second) return nullptr;
    char path[1024], name[256];
    if (!blit_font_file_for(cp, path, sizeof path, name, sizeof name)) return nullptr;
    const std::string key = std::string(path) + '\n' + name;
    for (const auto& [k, f] : chosen_)
        if (k == key) return f;  // (open already: it has not this one)
    int faces = 1;
    if (FT_Face probe; !FT_New_Face(lib_, path, -1, &probe)) {
        faces = static_cast<int>(probe->num_faces);
        FT_Done_Face(probe);
    }
    for (int i = 0; i < faces; ++i) {
        FT_Face face;
        if (FT_New_Face(lib_, path, i, &face)) continue;
        const char* ps = FT_Get_Postscript_Name(face);
        if ((faces > 1 && (!ps || std::strcmp(ps, name) != 0)) || !FT_IS_SCALABLE(face) ||
            FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(std::lround(px_ * 64)), 72, 72) || !FT_Get_Char_Index(face, cp)) {
            FT_Done_Face(face);
            continue;
        }
        fallbacks_.push_back(face);  // (and let go with them)
        chosen_.emplace_back(key, face);
        return face;
    }
    return nullptr;
}
#endif

std::string system_sans_font() {
#if BLIT_FONTCONFIG
    std::string path;
    int index = 0;
    std::vector<std::string> names;
    if (fc_match("sans-serif", "", &path, &index, &names) && index == 0) return path;
#endif
    return {};
}

const std::vector<FontFile>& font_fallbacks() {
    static const std::vector<FontFile> files = [] {
        std::vector<FontFile> out;
        for (const char* p : kFallbackFonts)
            if (FILE* f = std::fopen(p, "rb")) {
                std::fclose(f);
                out.push_back({p, 0});
            }
        return out;
    }();
    return files;
}

std::vector<FontFile> font_fallbacks_for(u32 cp) {
    std::vector<FontFile> out;
#if BLIT_FONTCONFIG
    if (const FcCharSet* all = installed_chars(); all && !FcCharSetHasChar(all, cp)) return out;  // (no font has it: a box, without asking)
    fc_ready();
    FcPattern* want = FcPatternCreate();
    FcCharSet* chars = FcCharSetCreate();
    if (!want || !chars) {
        if (want) FcPatternDestroy(want);
        if (chars) FcCharSetDestroy(chars);
        return out;
    }
    FcCharSetAddChar(chars, cp);
    FcPatternAddCharSet(want, FC_CHARSET, chars);
    FcPatternAddString(want, FC_FAMILY, reinterpret_cast<const FcChar8*>("monospace"));
    FcConfigSubstitute(nullptr, want, FcMatchPattern);
    FcDefaultSubstitute(want);
    FcResult result;
    FcFontSet* fonts = FcFontSort(nullptr, want, FcTrue, nullptr, &result);
    FcPatternDestroy(want);
    FcCharSetDestroy(chars);
    if (!fonts) return out;
    for (int i = 0; i < fonts->nfont && out.size() < 8; ++i) {
        FcPattern* f = fonts->fonts[i];
        FcCharSet* has = nullptr;
        FcBool colour = FcFalse;
        FcChar8* file = nullptr;
        int index = 0;
        if (FcPatternGetCharSet(f, FC_CHARSET, 0, &has) != FcResultMatch || !FcCharSetHasChar(has, cp)) continue;
        if (FcPatternGetBool(f, FC_COLOR, 0, &colour) == FcResultMatch && colour) continue;
        if (FcPatternGetString(f, FC_FILE, 0, &file) != FcResultMatch || !file) continue;
        FcPatternGetInteger(f, FC_INDEX, 0, &index);
        out.push_back({reinterpret_cast<const char*>(file), index});
    }
    FcFontSetDestroy(fonts);
#else
    (void)cp;
#endif
    return out;
}

// ---------------------------------------------------------------- drawn characters

bool Font::draw_box(u32 cp, u32 slot) {
    if (!draws_box(cp)) return false;
    // Each line character's arms, up, right, down, left: 0 none, 1 light,
    // 2 heavy (U+250C to U+254B in order, four digits each).
    static constexpr const char* kArms = "0110021001200220001100120021002211001200210022001001100220012002111012102110112021202210122022201011101220111021202120121022202201110112021102120121012202210222110111021201120221012102220122021111111212111212211111212121211222111122122122121222212222212222";
    // The double lines (U+2550 to U+256C): D a double arm, 1 a light one.
    static constexpr const char* kDouble = "0D0DD0D00D1001D00DD0001D00D100DD1D00D100DD00100DD001D00D1D10D1D0DDD0101DD0D1D0DD0D1D01D10DDD1D0DD101DD0D1D1DD1D1DDDD";
    char arms[5] = {};
    int corner = -1, quads = -1, eighths = 0, shade = 0, powerline = -1;
    int dashes = 0;      // a dashed line's dashes in a cell (2, 3, 4)
    int diagonal = 0;    // 1 ╱, 2 ╲, 3 ╳
    int braille = -1;    // a braille pattern's dots (bit k: dot k + 1)
    int sextants = -1;   // a sextant's sixths (bit 0 top left, 1 top right, ... 5 bottom right)
    float block[4] = {};  // a block element's rectangle, in eighths: x0, y0, x1, y1
    bool is_block = false;
    if (cp >= 0x250C && cp <= 0x254B) std::memcpy(arms, kArms + (cp - 0x250C) * 4, 4);
    else if (cp >= 0x2550 && cp <= 0x256C) std::memcpy(arms, kDouble + (cp - 0x2550) * 4, 4);
    else if (cp >= 0x2504 && cp <= 0x250B) {  // ┄ ┅ ┆ ┇ ┈ ┉ ┊ ┋
        const u32 k = cp - 0x2504;
        std::memcpy(arms, (k & 2) ? (k & 1 ? "2020" : "1010") : (k & 1 ? "0202" : "0101"), 4);
        dashes = k < 4 ? 3 : 4;
    } else if (cp >= 0x254C && cp <= 0x254F) {  // ╌ ╍ ╎ ╏
        const u32 k = cp - 0x254C;
        std::memcpy(arms, (k & 2) ? (k & 1 ? "2020" : "1010") : (k & 1 ? "0202" : "0101"), 4);
        dashes = 2;
    } else if (cp >= 0x2571 && cp <= 0x2573) diagonal = static_cast<int>(cp - 0x2570);
    else if (cp >= 0x2800 && cp <= 0x28FF) braille = static_cast<int>(cp - 0x2800);
    else if (cp >= 0x1FB00 && cp <= 0x1FB3B) {  // all 64 but none, all, the left half and the right half (which are ▌ and ▐), in order
        sextants = static_cast<int>(cp - 0x1FB00) + 1;
        if (sextants >= 21) ++sextants;
        if (sextants >= 42) ++sextants;
    }
    else if (cp >= 0x2500 && cp <= 0x2503) std::memcpy(arms, &"0101020210102020"[(cp - 0x2500) * 4], 4);
    else if (cp >= 0x2574 && cp <= 0x257F) std::memcpy(arms, &"000110000100001000022000020000200201102001022010"[(cp - 0x2574) * 4], 4);
    else if (cp >= 0x256D && cp <= 0x2570) corner = static_cast<int>(cp - 0x256D);  // ╭ ╮ ╯ ╰
    else if (cp == 0x2580) is_block = true, block[0] = 0, block[1] = 0, block[2] = 8, block[3] = 4;
    else if (cp >= 0x2581 && cp <= 0x2588) is_block = true, block[0] = 0, block[1] = static_cast<float>(8 - (cp - 0x2580)), block[2] = 8, block[3] = 8;
    else if (cp >= 0x2589 && cp <= 0x258F) is_block = true, block[0] = 0, block[1] = 0, block[2] = static_cast<float>(8 - (cp - 0x2588)), block[3] = 8;
    else if (cp == 0x2590) is_block = true, block[0] = 4, block[1] = 0, block[2] = 8, block[3] = 8;
    else if (cp >= 0x2591 && cp <= 0x2593) shade = static_cast<int>(cp - 0x2590);
    else if (cp == 0x2594) is_block = true, block[0] = 0, block[1] = 0, block[2] = 8, block[3] = 1;
    else if (cp == 0x2595) is_block = true, block[0] = 7, block[1] = 0, block[2] = 8, block[3] = 8;
    else if (cp >= 0x2596 && cp <= 0x259F) quads = "\x04\x08\x01\x0D\x09\x07\x0B\x02\x06\x0E"[cp - 0x2596];
    else if (cp >= 0xE0B0 && cp <= 0xE0B7) powerline = static_cast<int>(cp - 0xE0B0);
    else return false;
    (void)eighths;

    const int w = cell_w_, h = cell_h_;
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    const int light = std::max(1, line_px_), heavy = std::max(light + 1, light * 2);
    auto thick = [&](char a) { return a == '2' ? heavy : a == '1' ? light : 0; };
    // A line of thickness t through the middle: its pixels [lo, lo + t).
    auto lo_of = [](int size, int t) { return (size - t) / 2; };
    const int up = thick(arms[0]), right = thick(arms[1]), down = thick(arms[2]), left = thick(arms[3]);
    const int vt = std::max(up, down), ht = std::max(left, right);
    const bool dbl = std::strchr(arms, 'D') != nullptr;
    // A double line's two strokes, light, a light line apart: their middles
    // dd either side of the cell's middle (mx, my).
    const float lt = static_cast<float>(light), dd = lt;
    const float mx = static_cast<float>(lo_of(w, light)) + lt / 2, my = static_cast<float>(lo_of(h, light)) + lt / 2;
    // Where a stroke running towards the middle stops: at the stroke across
    // it on its own side, else the far one across, so that corners close and
    // a line passing through is not cut.
    auto stop = [&](char same, char other, float c, float sgn) {
        if (same) return same == 'D' ? c + sgn * dd : c;
        if (other) return other == 'D' ? c - sgn * dd : c;
        return c;
    };
    auto inside_double = [&](float u, float v) -> bool {
        auto arm = [&](int k) { return arms[k] == '0' ? '\0' : arms[k]; };  // (0: none)
        const char U = arm(0), R = arm(1), Dn = arm(2), L = arm(3);
        auto band = [&](float p, float at) { return p >= at - lt / 2 && p < at + lt / 2; };
        // Horizontal arms.
        for (int side = 0; side < 2; ++side) {  // right, left
            const char a = side == 0 ? R : L;
            if (!a) continue;
            const float sgn = side == 0 ? 1.0f : -1.0f;
            auto reaches = [&](float from) { return side == 0 ? u >= from - lt / 2 : u < from + lt / 2; };
            if (a == 'D') {
                if (band(v, my - dd) && reaches(stop(U, Dn, mx, sgn))) return true;
                if (band(v, my + dd) && reaches(stop(Dn, U, mx, sgn))) return true;
            } else if (band(v, my)) {
                const bool through = side == 0 ? L != 0 : R != 0;
                const bool vd = U == 'D' || Dn == 'D', vpass = U && Dn;
                const float from = through ? mx : vd ? (vpass ? mx + sgn * dd : mx - sgn * dd) : mx;
                if (reaches(from)) return true;
            }
        }
        // Vertical arms.
        for (int side = 0; side < 2; ++side) {  // down, up
            const char a = side == 0 ? Dn : U;
            if (!a) continue;
            const float sgn = side == 0 ? 1.0f : -1.0f;
            auto reaches = [&](float from) { return side == 0 ? v >= from - lt / 2 : v < from + lt / 2; };
            if (a == 'D') {
                if (band(u, mx - dd) && reaches(stop(L, R, my, sgn))) return true;
                if (band(u, mx + dd) && reaches(stop(R, L, my, sgn))) return true;
            } else if (band(u, mx)) {
                const bool through = side == 0 ? U != 0 : Dn != 0;
                const bool hd = L == 'D' || R == 'D', hpass = L && R;
                const float from = through ? my : hd ? (hpass ? my + sgn * dd : my - sgn * dd) : my;
                if (reaches(from)) return true;
            }
        }
        return false;
    };
    auto inside = [&](float u, float v) -> bool {
        if (dbl) return inside_double(u, v);
        if (arms[0] && dashes) {  // a dashed line: the line, with a gap in the middle of each of its parts
            const bool across = arms[1] != '0';
            const float along = across ? u : v, size = static_cast<float>(across ? w : h);
            const float part = size / static_cast<float>(dashes), in = std::fmod(along, part);
            const float gap = std::max(1.0f, part * 0.35f);
            if (in < gap / 2 || in >= part - gap / 2) return false;
            const int th = across ? ht : vt;
            const float lo = static_cast<float>(lo_of(across ? h : w, th)), at = across ? v : u;
            return at >= lo && at < lo + static_cast<float>(th);
        }
        if (diagonal) {  // ╱ from the top right to the bottom left, ╲ the other way, ╳ both
            const float fw = static_cast<float>(w), fh = static_cast<float>(h), len = std::sqrt(fw * fw + fh * fh);
            const bool rising = std::fabs(fh * u + fw * v - fw * fh) / len < lt / 2 + 0.25f;
            const bool falling = std::fabs(fh * u - fw * v) / len < lt / 2 + 0.25f;
            return ((diagonal & 1) && rising) || ((diagonal & 2) && falling);
        }
        if (braille >= 0) {  // dots 1 2 3 7 down the left, 4 5 6 8 down the right
            static constexpr int kCol[8] = {0, 0, 0, 1, 1, 1, 0, 1}, kRow[8] = {0, 1, 2, 0, 1, 2, 3, 3};
            const float cw = static_cast<float>(w) / 2, rh = static_cast<float>(h) / 4;
            const float r = std::max(0.75f, std::min(cw, rh) * 0.32f);
            for (int k = 0; k < 8; ++k) {
                if (!((braille >> k) & 1)) continue;
                const float dx = u - (static_cast<float>(kCol[k]) + 0.5f) * cw, dy = v - (static_cast<float>(kRow[k]) + 0.5f) * rh;
                if (dx * dx + dy * dy <= r * r) return true;
            }
            return false;
        }
        if (sextants >= 0) {
            const int col = u * 2 >= static_cast<float>(w) ? 1 : 0, row = std::min(2, static_cast<int>(v * 3 / static_cast<float>(h)));
            return (sextants >> (row * 2 + col)) & 1;
        }
        if (arms[0]) {
            // Arms meet in the middle: each reaches across the widest line it meets.
            const float cx0 = static_cast<float>(lo_of(w, up)), cy_end = static_cast<float>(lo_of(h, ht ? ht : up) + (ht ? ht : up));
            if (up && u >= cx0 && u < cx0 + static_cast<float>(up) && v < cy_end) return true;
            const float rx0 = static_cast<float>(lo_of(h, right)), rx_from = static_cast<float>(lo_of(w, vt ? vt : right));
            if (right && v >= rx0 && v < rx0 + static_cast<float>(right) && u >= rx_from) return true;
            const float dx0 = static_cast<float>(lo_of(w, down)), dy_from = static_cast<float>(lo_of(h, ht ? ht : down));
            if (down && u >= dx0 && u < dx0 + static_cast<float>(down) && v >= dy_from) return true;
            const float ly0 = static_cast<float>(lo_of(h, left)), lx_end = static_cast<float>(lo_of(w, vt ? vt : left) + (vt ? vt : left));
            if (left && v >= ly0 && v < ly0 + static_cast<float>(left) && u < lx_end) return true;
            return false;
        }
        if (corner >= 0) {  // a quarter circle between two arms, as wide as the cell
            const float t = static_cast<float>(light);
            const float cx = static_cast<float>(lo_of(w, light)) + t / 2, cy = static_cast<float>(lo_of(h, light)) + t / 2;
            const float sx_ = corner == 0 || corner == 3 ? 1.0f : -1.0f, sy_ = corner <= 1 ? 1.0f : -1.0f;
            const float r = std::min(static_cast<float>(w) / 2, static_cast<float>(h) / 2);
            const float ox = cx + sx_ * r, oy = cy + sy_ * r;
            if ((u - ox) * sx_ <= 0 && (v - oy) * sy_ <= 0) {
                const float d = std::sqrt((u - ox) * (u - ox) + (v - oy) * (v - oy));
                return std::fabs(d - r) < t / 2;
            }
            if ((v - oy) * sy_ > 0 && std::fabs(u - cx) < t / 2) return true;  // on to the edge it opens to
            if ((u - ox) * sx_ > 0 && std::fabs(v - cy) < t / 2) return true;
            return false;
        }
        if (is_block) return u * 8 >= block[0] * static_cast<float>(w) && u * 8 < block[2] * static_cast<float>(w) && v * 8 >= block[1] * static_cast<float>(h) && v * 8 < block[3] * static_cast<float>(h);
        if (quads >= 0) {
            const int q = (u * 2 >= static_cast<float>(w) ? 1 : 0) | (v * 2 >= static_cast<float>(h) ? 2 : 0);
            return (quads >> q) & 1;
        }
        if (powerline >= 0) {
            const float x = u / static_cast<float>(w), y = v / static_cast<float>(h);
            const float reach = 1.0f - std::fabs(y - 0.5f) * 2;  // how far the triangle's edge is from its base, at this height
            switch (powerline) {
                case 0: return x <= reach;         // ▶ solid
                case 2: return 1.0f - x <= reach;  // ◀ solid
                case 1:
                case 3: {                          // the thin ones: the triangle's two edges
                    const float along = powerline == 1 ? x : 1.0f - x;
                    return std::fabs(along - reach) * static_cast<float>(w) < static_cast<float>(light) * 0.75f;
                }
                case 4: return x * x + (y - 0.5f) * (y - 0.5f) * 4 <= 1;                   // a half disc on the left
                case 6: return (1 - x) * (1 - x) + (y - 0.5f) * (y - 0.5f) * 4 <= 1;       // and on the right
                case 5:
                case 7: {  // the thin ones: the half circle's edge
                    const float along = powerline == 5 ? x : 1 - x;
                    const float r = std::sqrt(along * along + (y - 0.5f) * (y - 0.5f) * 4);
                    return std::fabs(r - 1 + static_cast<float>(light) / static_cast<float>(w) / 2) * static_cast<float>(w) < static_cast<float>(light) * 0.75f;
                }
                default: return false;
            }
        }
        return false;
    };
    for (int y = 0; y < h; ++y) {
        u8* row = pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx;
        for (int x = 0; x < w; ++x) {
            if (shade) {
                row[x] = static_cast<u8>(shade * 64);
                continue;
            }
            int hits = 0;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                    hits += inside(static_cast<float>(x) + (static_cast<float>(i) + 0.5f) / 4, static_cast<float>(y) + (static_cast<float>(j) + 0.5f) / 4);
            row[x] = static_cast<u8>(hits * 255 / 16);
        }
    }
    mark_dirty(slot);
    return true;
}

void Font::draw_tofu(u32 slot, u32 width) {
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    const int w = cell_w_ * static_cast<int>(width), h = cell_h_;
    const int x0 = std::max(1, w / 6), x1 = w - x0, y0 = h / 5, y1 = h - y0;
    for (int y = 0; y < h; ++y) {
        u8* row = pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx;
        for (int x = 0; x < w; ++x) {
            bool edge = y >= y0 && y < y1 && x >= x0 && x < x1 &&
                        (y == y0 || y == y1 - 1 || x == x0 || x == x1 - 1);
            row[x] = edge ? 150 : 0;
        }
    }
    mark_dirty(slot);
}

// Loads one glyph of a style and renders it into the face's glyph slot,
// slanting and thickening the outline first if the style is made that way.
bool Font::render(const Style& st, u32 gid) {
    FT_Face f = st.face;
    if (!st.slant && !st.embolden)
        return !FT_Load_Glyph(f, gid, load_flags_ | FT_LOAD_RENDER) && f->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY;
    if (FT_Load_Glyph(f, gid, load_flags_ | FT_LOAD_NO_BITMAP)) return false;
    int shift = 0;
    if (f->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
        if (st.embolden) {
            FT_GlyphSlot_Embolden(f->glyph);
            // The outline grew to the right by em/24; keep it centred.
            shift = static_cast<int>((FT_MulFix(f->units_per_EM, f->size->metrics.y_scale) / 48 + 32) >> 6);
        }
        if (st.slant) {
            // The shear pivots on the baseline, which pushes the tops of
            // letters out of the cell; pivot around mid-height instead.
            FT_GlyphSlot_Oblique(f->glyph);
            shift += static_cast<int>(std::lround(px_ * 0.07f));
        }
    }
    if (FT_Render_Glyph(f->glyph, FT_LOAD_TARGET_MODE(load_flags_))) return false;
    f->glyph->bitmap_left -= shift;
    return f->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY;
}

// Copies the glyph a face has just rendered into a slot, clipped to it.
// Fallback glyphs are centred in the cell; the main font keeps its own side
// bearings.
void Font::set_gamma(float g) {
    g = std::clamp(g, 0.4f, 1.0f);
    if (gamma_set_ && g == gamma_) return;
    const bool reset = gamma_set_ || g != 1.0f;
    gamma_ = g;
    gamma_set_ = true;
    for (int i = 0; i < 256; ++i) gamma_lut_[i] = static_cast<u8>(std::lround(std::pow(i / 255.0, static_cast<double>(g)) * 255.0));
    if (!reset || !pixels_) return;
    reset_atlas();  // (the glyphs drawn so far drawn again, in the new weight, as they are asked for)
    // (The ASCII blocks are never asked for: now. The regular one first, which the others copy from.)
    for (u32 s = 0; s < kFaces; ++s)
        if (styles_[s].ready) draw_ascii(s);
}

// Copies the glyph a face has just rendered into a slot, clipped to it.
// Fallback glyphs (another font's: CJK, symbols, a Nerd Font's icons) are
// centred in the cell, and one bigger than the cell (wider, or reaching
// higher or lower than the line has room for) is made smaller to fit it,
// whole, rather than cut; the main font keeps its own side bearings.
void Font::put_glyph(FT_Face f, u32 slot, u32 width, bool centred) {
    const FT_Bitmap& bm = f->glyph->bitmap;
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    const int w = cell_w_ * static_cast<int>(width), h = cell_h_;
    for (int y = 0; y < h; ++y) std::memset(pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx, 0, static_cast<size_t>(w));

    const int bw = static_cast<int>(bm.width), bh = static_cast<int>(bm.rows);
    const int ox = centred ? (w - bw) / 2 : f->glyph->bitmap_left;
    const int oy = baseline_ - f->glyph->bitmap_top;
    if (centred && bw > 0 && bh > 0 && (bw > w || oy < 0 || oy + bh > h)) {
        // Fitted: the largest it can be in the cell (its proportions kept),
        // on the baseline if it then fits, else as near it as the cell
        // allows; each pixel the average of the coverage it takes in.
        const double k = std::min({1.0, static_cast<double>(w) / bw, static_cast<double>(h) / bh});
        const int tw = std::max(1, static_cast<int>(bw * k)), th = std::max(1, static_cast<int>(bh * k));
        const int x0 = (w - tw) / 2;
        const int y0 = std::clamp(baseline_ - static_cast<int>(std::lround(f->glyph->bitmap_top * k)), 0, h - th);
        for (int y = 0; y < th; ++y) {
            const int sy0 = static_cast<int>(y / k), sy1 = std::max(sy0 + 1, std::min(bh, static_cast<int>((y + 1) / k)));
            u8* dst = pixels_ + static_cast<size_t>(sy + y0 + y) * atlas_w_ + sx + x0;
            for (int x = 0; x < tw; ++x) {
                const int sx0 = static_cast<int>(x / k), sx1 = std::max(sx0 + 1, std::min(bw, static_cast<int>((x + 1) / k)));
                u32 sum = 0, n = 0;
                for (int yy = sy0; yy < sy1; ++yy) {
                    const u8* row = bm.buffer + static_cast<ptrdiff_t>(yy) * bm.pitch;
                    for (int xx = sx0; xx < sx1; ++xx, ++n) sum += row[xx];
                }
                dst[x] = gamma_lut_[n ? sum / n : 0];
            }
        }
        mark_dirty(slot);
        return;
    }
    for (int y = 0; y < bh; ++y) {
        int dy = oy + y;
        if (dy < 0 || dy >= h) continue;
        const u8* src = bm.buffer + static_cast<ptrdiff_t>(y) * bm.pitch;
        u8* dst = pixels_ + static_cast<size_t>(sy + dy) * atlas_w_ + sx;
        for (int x = 0; x < bw; ++x) {
            int dx = ox + x;
            if (dx >= 0 && dx < w) dst[dx] = gamma_lut_[src[x]];
        }
    }
    mark_dirty(slot);
}

void Font::blit_glyph(FT_Face f, u32 gid, u32 slot, u32 width, bool centred) {
    if (FT_Load_Glyph(f, gid, load_flags_ | FT_LOAD_RENDER) || f->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY)
        draw_tofu(slot, width);
    else
        put_glyph(f, slot, width, centred);
}

void Font::clear_slot(u32 slot) {
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    for (int y = 0; y < cell_h_; ++y) std::memset(pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx, 0, static_cast<size_t>(cell_w_));
    mark_dirty(slot);
}

void Font::copy_slot(u32 from, u32 to) {
    const int fx = static_cast<int>(from % cols_) * cell_w_, fy = static_cast<int>(from / cols_) * cell_h_;
    const int tx = static_cast<int>(to % cols_) * cell_w_, ty = static_cast<int>(to / cols_) * cell_h_;
    for (int y = 0; y < cell_h_; ++y)
        std::memcpy(pixels_ + static_cast<size_t>(ty + y) * atlas_w_ + tx, pixels_ + static_cast<size_t>(fy + y) * atlas_w_ + fx,
                    static_cast<size_t>(cell_w_));
    mark_dirty(to);
}

// ---------------------------------------------------------------- ligatures

// Slot holding the part of a glyph that falls into the cell `k` cells away
// from the glyph's own (k < 0 is to the left). The glyph must be the one
// currently rendered in the glyph slot of the style's face; `left` and `top` say where its
// bitmap sits relative to the pen. They are in the key: a glyph the shaper
// moves (a mark, a contextual alternate placed lower) is another slice
// from the same glyph where it is not moved.
u32 Font::slice_slot(u32 s, u32 gid, int k, int left, int top) {
    const u64 key = static_cast<u64>(s) << 50 | static_cast<u64>(gid & 0xFFFF) << 34 | static_cast<u64>((left + 2048) & 0xFFF) << 22 |
                    static_cast<u64>((top + 2048) & 0xFFF) << 10 | static_cast<u64>(k + 32);
    u32 mask = static_cast<u32>(slices_.size()) - 1;
    for (u32 h = hash_u64(key) & mask; slices_[h].key != kEmptyMark; h = (h + 1) & mask)
        if (slices_[h].key == key) {
            use(slices_[h].slot);
            return slices_[h].slot;
        }
    if (slices_used_ * 2 >= slices_.size()) reset_atlas();
    const u32 slot = alloc_slots(1);
    if (slot == kNoSlot) return kNoSlot;  // (held, and no room: the run is drawn without its ligatures)
    u32 h = hash_u64(key) & mask;
    while (slices_[h].key != kEmptyMark) h = (h + 1) & mask;
    slices_[h] = {key, slot};
    ++slices_used_;

    const FT_Bitmap& bm = styles_[s].face->glyph->bitmap;
    const int sx = static_cast<int>(slot % cols_) * cell_w_, sy = static_cast<int>(slot / cols_) * cell_h_;
    for (int y = 0; y < cell_h_; ++y)
        std::memset(pixels_ + static_cast<size_t>(sy + y) * atlas_w_ + sx, 0, static_cast<size_t>(cell_w_));
    const int ox = left - k * cell_w_, oy = baseline_ - top;
    for (int y = 0; y < static_cast<int>(bm.rows); ++y) {
        int dy = oy + y;
        if (dy < 0 || dy >= cell_h_) continue;
        const u8* src = bm.buffer + static_cast<ptrdiff_t>(y) * bm.pitch;
        u8* dst = pixels_ + static_cast<size_t>(sy + dy) * atlas_w_ + sx;
        for (int x = std::max(0, -ox); x < static_cast<int>(bm.width) && ox + x < cell_w_; ++x) dst[ox + x] = gamma_lut_[src[x]];
    }
    mark_dirty(slot);
    return slot;
}

// Shapes a run of ASCII characters in one style and works out which slot
// each of its cells shows.
void Font::shape_run(u32 s, const char* text, u32 n, u16* out) {
    Style& st = styles_[s];
    const u32 block = s << kStyleShift;
    auto plain = [&] {
        for (u32 i = 0; i < n; ++i) out[i] = static_cast<u16>(static_cast<u8>(text[i]) | block);
    };
    if (!st.sh) return plain();
    const auto glyphs = st.sh->shape(text, n);
    bool same = glyphs.size() == n;
    for (u32 i = 0; same && i < n; ++i)
        same = glyphs[i].gid == st.base_gid[static_cast<u8>(text[i])] && glyphs[i].cluster == i && !glyphs[i].dx && !glyphs[i].dy;
    if (same || glyphs.empty()) return plain();  // nothing joined

    bool inked[kMaxRun];
    for (u32 i = 0; i < n; ++i) {
        out[i] = 0;
        inked[i] = false;
    }
    const u32 gen = generation_;
    for (const ShapedGlyph& g : glyphs) {
        const u32 c = g.cluster;
        if (c >= n) continue;
        if (g.gid == st.base_gid[static_cast<u8>(text[c])] && !g.dx && !g.dy) {
            out[c] = static_cast<u16>(static_cast<u8>(text[c]) | block);  // unchanged: its usual slot
            inked[c] = true;
            continue;
        }
        if (!render(st, g.gid)) continue;
        const FT_Bitmap& bm = st.face->glyph->bitmap;
        if (bm.width == 0 || bm.rows == 0) continue;  // a blank spacer
        const int w = static_cast<int>(bm.width);
        const int left = st.face->glyph->bitmap_left + g.dx, top = st.face->glyph->bitmap_top + g.dy;
        const int k0 = std::max(-32, floor_div(left, cell_w_)), k1 = std::min(31, floor_div(left + w - 1, cell_w_));
        for (int k = k0; k <= k1; ++k) {
            const int t = static_cast<int>(c) + k;
            if (t < 0 || t >= static_cast<int>(n)) continue;
            if (k != 0) {
                // Into a neighbouring cell: only a real overlap counts, and
                // never over a cell that has ink of its own.
                const int lo = std::max(left, k * cell_w_), hi = std::min(left + w, (k + 1) * cell_w_);
                if (hi - lo < std::max(1, cell_w_ / 4) || inked[t]) continue;
            }
            const u32 slice = slice_slot(s, g.gid, k, left, top);
            if (slice == kNoSlot) return plain();
            out[t] = static_cast<u16>(slice);
            inked[t] = true;
            if (generation_ != gen) return plain();  // the atlas restarted; the frame is redone
        }
    }
}

// One run of joining characters, all in the same style (see ligate()).
void Font::ligate_run(u32* cells, u32 n) {
    while (n > kMaxRun) {
        ligate_run(cells, kMaxRun);
        cells += kMaxRun;
        n -= kMaxRun;
    }
    const u32 s = (cells[0] >> kStyleShift) & (kStyles - 1);
    const u32 gen = generation_;
    auto put = [&](u32 i, u32 slot) {
        cells[i] = (cells[i] & 0xFFFF0000u) | slot;
        use(slot);
    };
    char text[kMaxRun + 1];
    text[0] = static_cast<char>('0' + s);  // the long-run cache key starts with the style
    char* const chars = text + 1;

    if (n <= 8) {
        // The characters, one per byte; the spare top bits of the first two
        // hold the style.
        u64 key = (static_cast<u64>(s & 1) << 7) | (static_cast<u64>(s >> 1) << 15);
        for (u32 i = 0; i < n; ++i) key |= static_cast<u64>(cells[i] & 0x7F) << (8 * i);
        u32 mask = static_cast<u32>(short_runs_.size()) - 1;
        auto home_of = [&](u64 k) { return static_cast<u32>((k * 0x9E3779B97F4A7C15ull) >> 40) & mask; };
        auto home = [&] { return home_of(key); };
        for (u32 h = home(); short_runs_[h].key; h = (h + 1) & mask) {
            if (short_runs_[h].key == key) {
                for (u32 i = 0; i < n; ++i) put(i, short_runs_[h].slot[i]);
                return;
            }
        }
        u16 out[8] = {};
        for (u32 i = 0; i < n; ++i) chars[i] = static_cast<char>(cells[i] & 0x7F);
        shape_run(s, chars, n, out);
        for (u32 i = 0; i < n; ++i) put(i, out[i]);
        if (generation_ != gen) return;
        if (short_used_ * 2 >= short_runs_.size()) {
            // Half full. Text in several styles, or with many kinds of
            // operator, has more distinct runs than the table starts with:
            // it doubles, up to a size no real text reaches. (Emptying it
            // instead would have every run shaped again, frame after frame.)
            if (short_runs_.size() < kMaxShortRuns) {
                std::vector<ShortRun> old(short_runs_.size() * 2);
                old.swap(short_runs_);
                mask = static_cast<u32>(short_runs_.size()) - 1;
                for (const ShortRun& r : old) {
                    if (!r.key) continue;
                    u32 at = home_of(r.key);
                    while (short_runs_[at].key) at = (at + 1) & mask;
                    short_runs_[at] = r;
                }
            } else {
                std::fill(short_runs_.begin(), short_runs_.end(), ShortRun{});
                short_used_ = 0;
            }
        }
        u32 h = home();
        while (short_runs_[h].key) h = (h + 1) & mask;
        short_runs_[h].key = key;
        std::memcpy(short_runs_[h].slot, out, sizeof out);
        ++short_used_;
        return;
    }

    for (u32 i = 0; i < n; ++i) chars[i] = static_cast<char>(cells[i] & 0x7F);
    const std::string_view sv(text, n + 1);
    if (auto it = long_runs_.find(sv); it != long_runs_.end()) {
        for (u32 i = 0; i < n; ++i) put(i, it->second[i]);
        return;
    }
    u16 out[kMaxRun];
    shape_run(s, chars, n, out);
    for (u32 i = 0; i < n; ++i) put(i, out[i]);
    if (generation_ != gen) return;
    if (long_runs_.size() >= 4096) long_runs_.clear();
    long_runs_.emplace(std::string(sv), std::vector<u16>(out, out + n));
}

}  // namespace blit
