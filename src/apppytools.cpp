// (stub: filled in below)
#include "app.hpp"

namespace blit {

struct App::PyTools {};
App::PyTools& App::pytools() {
    if (!pytools_) pytools_ = std::make_shared<PyTools>();
    return *pytools_;
}
void App::py_packages() {}
void App::py_packages_fill(u64, const std::string&, const std::string&, bool) {}
void App::py_add_dependency(const std::string&) {}
void App::py_build_dist() {}
void App::py_wheel_contents(const std::string&) {}
void App::py_fixture_goto() {}
void App::nb_strip_filter() {}
void App::valgrind_run() {}
void App::valgrind_take(const std::string&, const std::string&) {}
void App::git_hook_failed(const std::string&, const std::vector<std::string>&, const std::string&) {}
void App::git_hook_again() {}
std::string App::pytools_dump(const std::string&) { return {}; }
void App::test_failure_show(size_t) {}
void App::test_failure_chosen() {}
void App::test_until_fails(size_t) {}
std::string App::test_failure_dump() { return {}; }
bool App::nb_command_mode() { return false; }

}  // namespace blit
