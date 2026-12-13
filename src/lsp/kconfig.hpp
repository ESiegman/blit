#pragma once
// An ESP-IDF project's Kconfig (M18), as `idf.py confserver` serves it
// (esp-idf-kconfig's kconfserver, protocol versions 1 to 3): its menus
// from build/config/kconfig_menus.json, which ESP-IDF writes as it
// configures (a list of items, each with "type" (menu, choice, bool, int,
// hex, string, float), "id", "name" (a symbol's), "title", "help",
// "range", "depends_on" and "children"), and the values, visibility,
// ranges and defaults the server sends: all of them first, then what each
// request changed.
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct KcValue {
    enum Kind : u8 { kNone, kBool, kInt, kString, kFloat };
    Kind kind = kNone;
    bool b = false;
    i64 i = 0;
    double f = 0;
    std::string s;
};

struct KcItem {
    std::string id, name, title, type, help, depends;  // (depends: its "depends on" expression)
    std::vector<u32> kids;
    u32 parent = ~0u;
    bool has_range = false;
    i64 lo = 0, hi = 0;
};

class Kconfig {
public:
    // The menus; false (why) when they are not kconfig_menus.json's.
    bool read_menus(std::string_view json, std::string* why);
    // A response of the server's taken in (the first: all of it). Its
    // errors, if it has any, in *errors. False when it is not JSON.
    bool take(std::string_view json, std::vector<std::string>* errors);

    const std::vector<KcItem>& items() const { return items_; }
    const std::vector<u32>& top() const { return top_; }
    int version() const { return version_; }

    // An item as the server keys it: its symbol's name, a menu's id.
    const std::string& key(u32 i) const { return items_[i].name.empty() ? items_[i].id : items_[i].name; }
    bool shown(u32 i) const;          // visible (a menu or symbol the server has not said of: shown)
    const KcValue* value(u32 i) const;
    bool is_default(u32 i) const;     // (v3: it has its default value; else taken to)
    // A choice's option that is chosen (~0u: none).
    u32 chosen(u32 choice) const;
    // What a row says: "[x] Title", "( ) Option", "Title: 115200",
    // "Title: Option chosen", a menu's title.
    std::string row_text(u32 i) const;
    // Its value alone: "115200", "0x1f", a string without its quotes.
    std::string value_text(u32 i) const;
    // Its value as it is set from text ("0x1f" or "1f" for hex, a number,
    // a string as it is); false (why) when the text is not one.
    bool parse(u32 i, std::string_view text, KcValue* out, std::string* why) const;

    // Requests: a symbol set, the configuration saved (to sdkconfig).
    std::string set_request(u32 i, const KcValue& v) const;
    std::string save_request() const;

    // The rows on show: items under the menus `open` (by index), each with
    // its depth; under a filter, those whose title or name has it (any
    // case), and the menus above them, open.
    struct Row {
        u32 item;
        u8 depth;
    };
    std::vector<Row> rows(const std::set<u32>& open, std::string_view filter) const;

private:
    std::vector<KcItem> items_;
    std::vector<u32> top_;
    int version_ = 2;
    std::map<std::string, KcValue> values_;
    std::map<std::string, bool> visible_, defaults_;
    std::map<std::string, std::pair<i64, i64>> ranges_;
};

}  // namespace blit
