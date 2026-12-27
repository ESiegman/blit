// The files in a filesystem image (fsfiles.hpp).

#include "fsfiles.hpp"

#include "flashwear.hpp"
#include "nest.hpp"

namespace blit {

bool fs_image_files(std::shared_ptr<const std::string> bytes, FsKind kind, Archive* out, std::string* why) {
    size_t from = 0;
    if (kind == FsKind::kFat && kWearEsp.here(*bytes)) {
        std::string plain;
        if (!wear_esp_plain(*bytes, &plain, why)) return false;
        bytes = std::make_shared<const std::string>(std::move(plain));
    } else if (kind == FsKind::kFat && fs_image_kind(std::string_view(*bytes).substr(0, 512)) != FsKind::kFat) {
        from = 4096;  // (the layer's spare, its state cut off)
    }
    const NestKind* const k = kind == FsKind::kFat ? &kNestFat : kind == FsKind::kLittlefs ? &kNestLittlefs : kind == FsKind::kSpiffs ? &kNestSpiffs : nullptr;
    NestFound f;
    if (!k || from >= bytes->size() || !k->here(*bytes, from, &f)) return *why = std::string("no ") + fs_kind_name(kind) + " filesystem is in it", false;
    return k->open(std::string_view(*bytes).substr(from), bytes, {}, out, why);
}

}  // namespace blit
