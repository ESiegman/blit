// libFuzzer: a web page (htmldoc.hpp), as the Docs tab reads one it has
// fetched: its Markdown and its title, and an address joined to the page's.
#include <cstdint>
#include <string>
#include <string_view>

#include "htmldoc.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (256u << 10)) return 0;  // (a long page: past it, only slower)
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    (void)blit::html_read(text, "https://docs.invalid/a/b.html?q#top");
    // The first line as an address, joined to the second, and to one that is whole.
    const std::string_view line = text.substr(0, text.find('\n')).substr(0, 4096);
    const std::string_view rest = text.substr(line.size()).substr(0, 4096);
    (void)blit::url_join("https://" + std::string(line), rest);
    (void)blit::url_join("https://docs.invalid/a/b.html?q#top", line);
    return 0;
}
