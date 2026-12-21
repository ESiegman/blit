// The reference slot's list: pinned, cycled, unpinned, and as a session's lines (refslot.hpp).
#include "refslot.hpp"

#include <algorithm>
#include <charconv>

namespace blit {

bool ref_name_ok(std::string_view name) { return !name.empty() && name.find_first_of("\t\n\r") == std::string_view::npos; }

size_t RefSlot::find(const RefEntry& e) const {
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i] == e) return i;
    return list.size();
}

bool RefSlot::pin(const RefEntry& e) {
    if (!ref_name_ok(e.name)) return false;
    if (const size_t at = find(e); at < list.size()) {
        front = at;
        return true;
    }
    const size_t at = list.empty() ? 0 : std::min(front, list.size() - 1) + 1;
    list.insert(list.begin() + static_cast<std::ptrdiff_t>(at), e);
    front = at;
    if (list.size() > kMax) {  // (the first goes: the one just pinned is after the one on show, never first)
        list.erase(list.begin());
        --front;
    }
    return true;
}

bool RefSlot::unpin(size_t i) {
    if (i >= list.size()) return false;
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
    if (list.empty()) front = 0;
    else if (front > i || front >= list.size()) front = front > 0 ? front - 1 : 0;
    return true;
}

void RefSlot::cycle(int by) {
    if (list.empty()) return;
    const long n = static_cast<long>(list.size());
    front = static_cast<size_t>(((static_cast<long>(std::min(front, list.size() - 1)) + by) % n + n) % n);
}

std::string RefSlot::text() const {
    std::string out;
    for (const RefEntry& e : list)
        if (ref_name_ok(e.name)) out += std::string("ref\t") + (e.kind == RefEntry::kTool ? "tool" : "file") + "\t" + e.name + "\n";
    if (!out.empty()) out += "reffront\t" + std::to_string(std::min(front, list.size() - 1)) + "\n";
    return out;
}

bool RefSlot::line(std::string_view l) {
    if (l.starts_with("reffront\t")) {
        const std::string_view n = l.substr(9);
        size_t v = 0;
        if (std::from_chars(n.data(), n.data() + n.size(), v).ec != std::errc{}) return false;
        front = v;
        return true;
    }
    if (!l.starts_with("ref\t") || list.size() >= kMax) return false;
    l.remove_prefix(4);
    const size_t tab = l.find('\t');
    if (tab == std::string_view::npos) return false;
    const std::string_view kind = l.substr(0, tab), name = l.substr(tab + 1);
    if ((kind != "file" && kind != "tool") || !ref_name_ok(name)) return false;
    RefEntry e{kind == "tool" ? RefEntry::kTool : RefEntry::kFile, std::string(name)};
    if (find(e) < list.size()) return false;
    list.push_back(std::move(e));
    return true;
}

}  // namespace blit
