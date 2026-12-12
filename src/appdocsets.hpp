#pragma once
// Dash docsets and Zeal's, searched and opened in the Docs tab; markup
// files (AsciiDoc, reStructuredText, Org) read as pages (appdocsets.cpp): a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class DocsetsFeature {
public:
    explicit DocsetsFeature(AppCore& core) : core_(core) {}
    bool open(size_t set, const std::string& path, const std::string& title = {});
    bool lookup(const std::string& name);
    void entries(std::vector<std::string>* items, std::vector<std::pair<size_t, std::string>>* where);
    void search();
    static bool is_markup_path(const std::string& path);
    void markup_open();
    bool markup_busy() const;
    void markup_done();
    const std::string& markup_engine() const { return markup_engine_; }  // (the tests: the program the last one was read through)

private:
    struct MarkupUi;
    struct Docsets& docsets();  // Dash's and Zeal's docsets: read where they keep them
    AppCore& core_;
    std::shared_ptr<struct Docsets> docsets_;
    std::shared_ptr<MarkupUi> markup_ui_;
    std::string markup_engine_;
};

}  // namespace blit
