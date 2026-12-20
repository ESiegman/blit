// "Show the toolchains and PATH": toolchains.hpp's report, made on a
// worker (each program found is run to say its version) and shown in a
// tab of text, the project's build folders' compilers with it.
#include "appdoctor.hpp"

#include "toolchains.hpp"

namespace blit {

void DoctorFeature::toolchains_show() {
    if (asking_) return;
    asking_ = true;
    status_.notify("Asking the toolchains their versions\xE2\x80\xA6");
    const std::string root = workspace_.work_root();
    tasks_.job([this, root](std::stop_token) -> std::function<void()> {
        std::string text = "The compilers, debuggers and build tools that programs blit starts would run (PATH as blit has it), each with its version and "
                           "the copies PATH hides behind it; versions that should agree and do not; and what PATH's and the library paths' folders hide "
                           "of each other. blit --doctor prints the same.\n\n";
        text += toolchain_text(toolchain_report(root), 12);
        return [this, text = std::move(text)] {
            asking_ = false;
            status_.unnotify("Asking the toolchains their versions\xE2\x80\xA6");
            layout_.text_tab("Toolchains and PATH", text);
        };
    });
}

}  // namespace blit
