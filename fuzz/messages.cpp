// libFuzzer: binary messages (msgtree.hpp), whatever the format: the bytes
// after the first, which says which; for those read by a .proto or a .ksy,
// that description, a NUL, and the bytes. The tree is shown and copied as
// JSON, what is read later read, and its bytes looked for.
#include <cstdint>
#include <memory>

#include "msgtree.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    using namespace blit;
    if (size < 2) return 0;
    std::string_view in = fuzz::bytes(data, size).substr(1);
    MsgAsk ask;
    ask.format = &msg_formats()[data[0] % msg_formats().size()];
    std::string description;
    if (!ask.format->description.empty()) {
        description = fuzz::take(&in);
        ask.description = "x" + std::string(ask.format->description);
    }
    ask.bytes = std::make_shared<const std::string>(in);
    ask.file = [&](const std::string& path, std::string* text) { return path == ask.description && (*text = description, true); };
    for (u64 at = 0; at < size; at += 3) ask.chosen[at] = data[0] >> 4;
    if (ask.format->fits) (void)ask.format->fits(in);
    auto tree = std::make_shared<MsgTree>();
    std::string why;
    if (!msg_read(ask, tree.get(), &why)) return 0;
    if (tree->more)
        for (u32 i = 0; i < tree->nodes.size() && i < 2000; ++i)
            if ((*tree)[i].ref) tree->more->open(*tree, i, {});
    MsgPage page(tree, "x");
    page.open_all(0);
    (void)page.fill();
    (void)tree->json(0);
    (void)tree->at_byte(size / 2);
    return 0;
}
