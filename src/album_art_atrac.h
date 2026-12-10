#pragma once

#include "foobar_common.h"

namespace atrac_plugin {

class album_art_extractor_atrac : public album_art_extractor_v2 {
public:
    bool is_our_path(const char* p_path, const char* p_extension) override;
    album_art_extractor_instance_ptr open(file_ptr p_filehint, const char* p_path,
                                          abort_callback& p_abort) override;
    GUID get_guid() override;
};

class album_art_editor_atrac : public album_art_editor_v2 {
public:
    bool is_our_path(const char* p_path, const char* p_extension) override;
    album_art_editor_instance_ptr open(file_ptr p_filehint, const char* p_path,
                                       abort_callback& p_abort) override;
    GUID get_guid() override;
};

}  // namespace atrac_plugin
