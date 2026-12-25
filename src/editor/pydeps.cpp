#include "pydeps.hpp"

#include <algorithm>
#include <cctype>

namespace blit {

std::string normal_name(std::string s) {
    for (char& c : s) c = c == '_' || c == '.' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::map<std::string, std::string> lock_pins(std::string_view text, bool toml) {
    std::map<std::string, std::string> out;
    std::string name;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (toml) {
            auto value = [&](std::string_view key) -> std::string {
                if (!l.starts_with(key)) return {};
                const size_t q = l.find('"'), e = q == std::string_view::npos ? q : l.find('"', q + 1);
                return e == std::string_view::npos ? std::string() : std::string(l.substr(q + 1, e - q - 1));
            };
            if (l == "[[package]]") name.clear();
            else if (std::string n = value("name = "); !n.empty()) name = normal_name(n);
            else if (std::string v = value("version = "); !v.empty() && !name.empty()) out[name] = v, name.clear();
            continue;
        }
        if (const size_t hash = l.find('#'); hash != std::string_view::npos) l = l.substr(0, hash);
        const size_t eq = l.find("==");
        if (eq == std::string_view::npos || l.starts_with('-')) continue;
        std::string n(l.substr(0, eq)), v(l.substr(eq + 2));
        if (const size_t br = n.find('['); br != std::string::npos) n.resize(br);
        while (!n.empty() && n.back() == ' ') n.pop_back();
        if (const size_t sc = v.find_first_of(" ;\\"); sc != std::string::npos) v.resize(sc);
        if (!n.empty() && !v.empty()) out[normal_name(n)] = v;
    }
    return out;
}

std::string distribution_of(std::string module) {
    static const std::map<std::string, std::string> known = {
        {"cv2", "opencv-python"}, {"PIL", "pillow"}, {"sklearn", "scikit-learn"}, {"skimage", "scikit-image"}, {"yaml", "pyyaml"},
        {"bs4", "beautifulsoup4"}, {"dateutil", "python-dateutil"}, {"dotenv", "python-dotenv"}, {"jwt", "pyjwt"}, {"serial", "pyserial"},
        {"usb", "pyusb"}, {"Crypto", "pycryptodome"}, {"OpenGL", "pyopengl"}, {"attr", "attrs"}, {"google.protobuf", "protobuf"}, {"google.auth", "google-auth"}, {"google.oauth2", "google-auth"}, {"google.api_core", "google-api-core"},
        {"google.cloud.storage", "google-cloud-storage"}, {"google.cloud.bigquery", "google-cloud-bigquery"}, {"google.cloud.pubsub", "google-cloud-pubsub"}, {"google.cloud.pubsub_v1", "google-cloud-pubsub"},
        {"googleapiclient", "google-api-python-client"}, {"google", ""}, {"zmq", "pyzmq"},
        {"magic", "python-magic"}, {"docx", "python-docx"}, {"pptx", "python-pptx"}, {"fitz", "pymupdf"}, {"wx", "wxpython"}, {"gi", "pygobject"}};
    // (The longest name there is an entry for: a namespace's packages, each its own distribution.)
    for (std::string m = module;; m.resize(m.rfind('.'))) {
        if (const auto it = known.find(m); it != known.end()) return it->second;
        if (m.find('.') == std::string::npos) break;
    }
    std::string d = module.substr(0, module.find('.'));
    std::ranges::replace(d, '_', '-');
    return d;
}

}  // namespace blit
