#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <SDK/foobar2000-lite.h>
#include <SDK/input_impl.h>
#include <SDK/file_info.h>
#include <SDK/componentversion.h>
#include <SDK/input_file_type.h>
#include <SDK/album_art_helpers.h>

#include <string>
#include <string_view>

namespace atrac_plugin {

extern const GUID kComponentGuid;

bool is_supported_extension(const char* extension);
std::wstring resolve_native_path(const char* path, abort_callback& abort);
std::string lowercase_ascii(std::string_view text);

}  // namespace atrac_plugin
