#include "foobar_common.h"

#include "ea3.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace atrac_plugin {

const GUID kComponentGuid = {0x7f8f4a2e, 0x3b64, 0x4f5d,
                             {0x9a, 0x1c, 0x2d, 0x3e, 0x4f, 0x50, 0x61, 0x72}};

bool is_supported_extension(const char* extension) {
    if (extension == nullptr || *extension == '\0') {
        return false;
    }
    const std::string ext = lowercase_ascii(extension);
    return ext == "oma" || ext == "ea3" || ext == "oma3" || ext == "at3" ||
           ext == "aa3";
}

std::wstring resolve_native_path(const char* path, abort_callback& abort) {
    if (path == nullptr || *path == '\0') {
        throw exception_io_data("ATRAC3 OMA input: empty file path");
    }
    pfc::string8 native;
    filesystem::g_get_native_path(path, native, abort);
    if (native.is_empty() || std::strstr(native.get_ptr(), "://") != nullptr) {
        throw exception_io_data("ATRAC3 OMA input requires a local file path");
    }
    std::wstring wide = wide_from_utf8(native.get_ptr());
    if (wide.empty()) {
        throw exception_io_data("ATRAC3 OMA input: cannot convert file path to UTF-16");
    }
    return wide;
}

std::string lowercase_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char value : text) {
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(value))));
    }
    return out;
}

}  // namespace atrac_plugin
