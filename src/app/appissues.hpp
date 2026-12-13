#pragma once
// The repository's GitHub issues, listed, opened, commented on, closed and
// opened again through gh (appissues.cpp): a feature of its own, through
// AppCore.
#include <map>

#include "appcore.hpp"

namespace blit {

class IssuesFeature {
public:
    explicit IssuesFeature(AppCore& core) : core_(core) {}
    void list();
    void tell(const std::string& what);
    void create();

private:
    void tab(i64 n);
    i64 here();
    AppCore& core_;
    std::map<i64, u64> issue_tabs_;  // (each issue's tab, by its number)
};

}  // namespace blit
