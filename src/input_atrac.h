#pragma once

#include "decoder_process.h"
#include "ea3.h"
#include "foobar_common.h"

#include <string>

namespace atrac_plugin {

class input_atrac : public input_stubs {
public:
    void open(file_ptr p_filehint, const char* p_path, t_input_open_reason p_reason,
              abort_callback& p_abort);
    void get_info(file_info& p_info, abort_callback& p_abort);
    t_filestats2 get_stats2(uint32_t flags, abort_callback& p_abort);
    void decode_initialize(unsigned p_flags, abort_callback& p_abort);
    bool decode_run(audio_chunk& p_chunk, abort_callback& p_abort);
    void decode_seek(double p_seconds, abort_callback& p_abort);
    bool decode_can_seek();
    void retag(const file_info& p_info, abort_callback& p_abort);
    void remove_tags(abort_callback& p_abort);

    static bool g_is_our_content_type(const char* p_content_type);
    static bool g_is_our_path(const char* p_path, const char* p_extension);
    static const char* g_get_name();
    static GUID g_get_guid();
    static bool g_fallback_is_our_payload(const void* bytes, std::size_t bytes_avail,
                                          t_filesize bytes_whole);

private:
    void refresh_info();

    std::string m_path;
    std::wstring m_native_path;
    OmaInfo m_info;
    DecoderProcess m_decoder;
    bool m_at_end = false;
};

}  // namespace atrac_plugin
