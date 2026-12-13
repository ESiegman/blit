#pragma once
// JSON as a tree: "Show as a tree" opens a tab of a JSON file's tree, to
// fold, filter, copy from and see as a table (appjson.cpp): a feature of
// its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "appcore.hpp"
#include "json.hpp"

namespace blit {

class JsonTreeFeature {
public:
    explicit JsonTreeFeature(AppCore& core) : core_(core) {}
    bool busy() const;
    void tree_open();
    void done();
    std::string at(const Doc& d) const;  // (the path of the line the cursor is on: the status bar's)
    const std::string& clip() const { return clip_; }
    bool key(const SDL_KeyboardEvent& k);
    void open_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read);

private:
    struct JsonUi;
    std::shared_ptr<JsonUi>& ui_made();
    void fill(Doc& d, const std::string& keep);
    static std::string host_of(const std::string& path);
    void filter(u64 doc, const std::string& expr);
    void table(Doc& d, json::Value v, const std::string& path);
    AppCore& core_;
    std::shared_ptr<JsonUi> ui_state_;
    std::string clip_;  // (what yp, yy copied last: the tests')
};

}  // namespace blit
