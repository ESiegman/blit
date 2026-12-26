#include "forgetab.hpp"

#include <algorithm>

#include "doc.hpp"
#include "docsaccess.hpp"

namespace blit {

void ForgeText::put(std::string_view line) {
    text += line;
    text += '\n';
    ++lines;
}

void ForgeText::block(std::string_view body) {
    for (size_t at = 0; at <= body.size();) {
        const size_t nl = std::min(body.find('\n', at), body.size());
        std::string l(body.substr(at, nl - at));
        std::erase(l, '\r');
        put(l);
        at = nl + 1;
    }
}

void ForgeText::title(i64 n, std::string_view title, std::string_view said, std::string_view url) {
    put("# #" + std::to_string(n) + " " + std::string(title));
    put("");
    put(said);
    if (!url.empty()) put(url);
}

void ForgeText::section(std::string_view name) {
    put("");
    put("## " + std::string(name));
}

void ForgeText::description(std::string_view body) {
    section("Description");
    put("");
    if (body.find_first_not_of(" \n\r") == std::string_view::npos) put("(none)");
    else block(docs_markdown(body));
}

void ForgeText::conversation(std::span<const PrView::Said> all) {
    section("Conversation");
    for (const PrView::Said& c : all) {
        put("");
        put("### " + c.author + " \xC2\xB7 " + c.when.substr(0, 10));
        put("");
        block(docs_markdown(c.body));
    }
    if (all.empty()) put(""), put("(none)");
}

Doc& ForgeTabs::open(const std::string& root, i64 n, std::string text, std::string url) {
    while (text.ends_with('\n')) text.pop_back();
    Tab& t = tabs_[{root, n}];
    t.opened = ++opened_;
    t.url = std::move(url);
    Doc& d = *panels_.view_open(&t.id, (std::string(kind_) + " #" + std::to_string(n)).c_str());
    d.measurer = {};
    d.ed.open_bytes({}, text);
    d.ed.mark_saved();
    d.wrap_choice = 1;
    code_.set_language(d, "markdown");
    return d;
}

std::string ForgeTabs::url(const std::string& root, i64 n) const {
    const auto it = tabs_.find({root, n});
    return it == tabs_.end() ? std::string() : it->second.url;
}

const ForgeTabs::Key* ForgeTabs::front() const {
    const Doc* d = docs_.front_doc();
    if (d)
        for (const auto& [key, t] : tabs_)
            if (t.id == d->id) return &key;
    return nullptr;
}

i64 ForgeTabs::here(const std::string& root) const {
    if (const Key* key = front()) return key->first == root ? key->second : 0;
    u64 last = 0;
    i64 n = 0;
    for (const auto& [key, t] : tabs_)
        if (key.first == root && t.opened > last && panels_.tab_open(t.id)) last = t.opened, n = key.second;
    return n;
}

void forge_comment(Status& status, const std::string& what, const std::string& server, std::function<void(const std::string& text)> send) {
    status.ask("Comment on " + what, {}, [&status, what, server, send = std::move(send)](const std::string& text) {
        if (!text.empty() && status.confirm("Post this comment on " + what + " on " + server + "?\n\n" + text, "Post")) send(text);
    });
}

}  // namespace blit
