#include "input_atrac.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace atrac_plugin {
namespace {

struct FieldMapping {
    const char* frame_id;
    const char* metadata_name;
};

constexpr FieldMapping kFieldMappings[] = {
    {"TIT2", "title"},       {"TPE1", "artist"},     {"TALB", "album"},
    {"TPE2", "album artist"}, {"TRCK", "tracknumber"}, {"TPOS", "discnumber"},
    {"TYER", "date"},        {"TCON", "genre"},      {"TCOM", "composer"},
    {"TEXT", "lyricist"},    {"TCOP", "copyright"},  {"TPUB", "publisher"},
    {"TSRC", "isrc"},        {"TIT3", "subtitle"},   {"TIT1", "grouping"},
    {"TBPM", "bpm"},
};

const char* metadata_name_for_frame(const std::string& id) {
    for (const FieldMapping& mapping : kFieldMappings) {
        if (id == mapping.frame_id) {
            return mapping.metadata_name;
        }
    }
    return nullptr;
}

bool is_raw_frame_name(const std::string& name) {
    if (name.size() != 4) {
        return false;
    }
    for (char value : name) {
        if (!((value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9'))) {
            return false;
        }
    }
    return name[0] == 'T';
}

std::optional<std::string> frame_id_for_metadata_name(const std::string& name) {
    const std::string lower = lowercase_ascii(name);
    for (const FieldMapping& mapping : kFieldMappings) {
        if (lower == mapping.metadata_name) {
            return std::string(mapping.frame_id);
        }
    }
    if (lower == "albumartist") {
        return std::string("TPE2");
    }
    if (lower == "track" || lower == "track number") {
        return std::string("TRCK");
    }
    if (lower == "disc" || lower == "disc number") {
        return std::string("TPOS");
    }
    if (lower == "year") {
        return std::string("TYER");
    }
    if (is_raw_frame_name(name)) {
        return name;
    }
    return std::nullopt;
}

bool is_text_frame(const std::string& id) {
    if (id.size() != 4) {
        return false;
    }
    return id[0] == 'T' || id == "COMM" || id == "USLT";
}

void add_metadata(file_info& info, const std::string& name, const std::string& value) {
    if (name.empty()) {
        return;
    }
    info.meta_add(name.c_str(), value.c_str());
}

void add_metadata_from_frames(file_info& info, const std::vector<Ea3Frame>& frames) {
    for (const Ea3Frame& frame : frames) {
        std::vector<TextEntry> entries;
        if (!text_entries_from_frame(frame, entries)) {
            continue;
        }
        for (const TextEntry& entry : entries) {
            std::string name = entry.name;
            if (const char* mapped = metadata_name_for_frame(name)) {
                name = mapped;
            } else if (name == "COMM") {
                name = "comment";
            } else if (name == "USLT") {
                name = "lyrics";
            }
            add_metadata(info, name, entry.value);
        }
    }
}

std::vector<Ea3Frame> frames_from_file_info(const std::vector<Ea3Frame>& current,
                                            const file_info& info) {
    std::vector<Ea3Frame> frames;
    frames.reserve(current.size() + info.meta_get_count() * 2);
    for (const Ea3Frame& frame : current) {
        if (!is_text_frame(frame.id)) {
            frames.push_back(frame);
        }
    }

    const t_size count = info.meta_get_count();
    const auto first_value_for = [&](std::initializer_list<const char*> names) {
        for (t_size index = 0; index < count; ++index) {
            const char* raw_name = info.meta_enum_name(index);
            if (raw_name == nullptr) {
                continue;
            }
            const std::string lower = lowercase_ascii(raw_name);
            for (const char* name : names) {
                if (lower != name || info.meta_enum_value_count(index) == 0) {
                    continue;
                }
                const char* raw_value = info.meta_enum_value(index, 0);
                if (raw_value != nullptr && *raw_value != '\0') {
                    return std::string(raw_value);
                }
            }
        }
        return std::string();
    };
    const std::string track_total = first_value_for({"tracktotal", "totaltracks"});
    const std::string disc_total = first_value_for({"disctotal", "totaldiscs"});

    for (t_size index = 0; index < count; ++index) {
        const char* raw_name = info.meta_enum_name(index);
        if (raw_name == nullptr) {
            continue;
        }
        const std::string name = raw_name;
        const t_size value_count = info.meta_enum_value_count(index);
        for (t_size value_index = 0; value_index < value_count; ++value_index) {
            const char* raw_value = info.meta_enum_value(index, value_index);
            if (raw_value == nullptr || *raw_value == '\0') {
                continue;
            }
            const std::string value = raw_value;
            const std::string lower = lowercase_ascii(name);
            if (lower == "comment") {
                frames.push_back(make_comment_frame(value));
            } else if (lower == "lyrics") {
                frames.push_back(make_lyrics_frame(value));
            } else if (lower == "tracktotal" || lower == "totaltracks" ||
                       lower == "disctotal" || lower == "totaldiscs") {
                continue;
            } else if (lower == "tracknumber" || lower == "track" ||
                       lower == "track number") {
                std::string combined = value;
                if (!track_total.empty() &&
                    combined.find('/') == std::string::npos) {
                    combined += '/';
                    combined += track_total;
                }
                frames.push_back(make_text_frame("TRCK", combined));
            } else if (lower == "discnumber" || lower == "disc" ||
                       lower == "disc number") {
                std::string combined = value;
                if (!disc_total.empty() &&
                    combined.find('/') == std::string::npos) {
                    combined += '/';
                    combined += disc_total;
                }
                frames.push_back(make_text_frame("TPOS", combined));
            } else if (const auto id = frame_id_for_metadata_name(name)) {
                frames.push_back(make_text_frame(*id, value));
            } else {
                frames.push_back(make_txxx_frame(name, value));
            }
        }
    }
    return frames;
}

}  // namespace

void input_atrac::open(file_ptr p_filehint, const char* p_path,
                       t_input_open_reason p_reason, abort_callback& p_abort) {
    m_decoder.stop();
    m_at_end = false;
    m_info = OmaInfo{};
    m_path = p_path != nullptr ? p_path : "";
    m_native_path = resolve_native_path(p_path, p_abort);

    service_ptr_t<file> file = p_filehint;
    input_open_file_helper(file, p_path, p_reason, p_abort);

    std::string error;
    if (!parse_oma_info(m_native_path, m_info, error)) {
        throw exception_io_data(error.c_str());
    }
}

void input_atrac::get_info(file_info& p_info, abort_callback& p_abort) {
    (void)p_abort;
    p_info.set_length(m_info.duration_seconds);
    p_info.info_set_int("samplerate", static_cast<t_int64>(m_info.sample_rate));
    p_info.info_set_int("channels", static_cast<t_int64>(m_info.channels));
    p_info.info_set_int("bitspersample", static_cast<t_int64>(m_info.bits_per_sample));
    p_info.info_set("encoding", "lossy");
    p_info.info_set("codec", m_info.codec_name());
    p_info.info_set("codec_profile", m_info.profile_name());
    if (m_info.bitrate_kbps != 0) {
        p_info.info_set_bitrate(m_info.bitrate_kbps);
    }

    add_metadata_from_frames(p_info, m_info.frames);

}

t_filestats2 input_atrac::get_stats2(uint32_t flags, abort_callback& p_abort) {
    return filesystem::g_get_stats2(m_path.c_str(), flags, p_abort);
}

void input_atrac::decode_initialize(unsigned p_flags, abort_callback& p_abort) {
    (void)p_flags;
    (void)p_abort;
    std::string error;
    if (!m_decoder.start(m_native_path, error)) {
        throw exception_io_data(error.c_str());
    }
    m_at_end = false;
}

bool input_atrac::decode_run(audio_chunk& p_chunk, abort_callback& p_abort) {
    if (m_at_end) {
        return false;
    }
    std::vector<std::uint8_t> pcm;
    if (!m_decoder.read_pcm(pcm, 64 * 1024, p_abort)) {
        m_at_end = true;
        return false;
    }
    p_chunk.set_data_fixedpoint_signed(pcm.data(), pcm.size(), m_info.sample_rate,
                                       m_info.channels, m_info.bits_per_sample,
                                       audio_chunk::g_guess_channel_config(m_info.channels));
    return true;
}

void input_atrac::decode_seek(double p_seconds, abort_callback& p_abort) {
    const unsigned sample_rate =
        m_info.sample_rate != 0 ? m_info.sample_rate : 44100;
    const double clamped_seconds = std::max(0.0, p_seconds);
    const std::uint64_t requested =
        static_cast<std::uint64_t>(std::llround(clamped_seconds * sample_rate));
    const std::uint64_t total_samples = m_info.pcm_bytes / 4;
    const std::uint64_t target_samples = std::min(requested, total_samples);
    const std::uint64_t target_bytes = target_samples * 4;

    if (target_bytes >= m_info.pcm_bytes) {
        m_decoder.stop();
        m_at_end = true;
        return;
    }

    if (m_decoder.is_running() && target_bytes >= m_decoder.position_bytes()) {
        m_decoder.skip_pcm(target_bytes - m_decoder.position_bytes(), p_abort);
    } else {
        std::string error;
        if (!m_decoder.start(m_native_path, error)) {
            throw exception_io_data(error.c_str());
        }
        m_decoder.skip_pcm(target_bytes, p_abort);
    }
    m_at_end = false;
}

bool input_atrac::decode_can_seek() { return true; }

void input_atrac::retag(const file_info& p_info, abort_callback& p_abort) {
    (void)p_abort;
    OmaInfo current;
    std::string error;
    if (!parse_oma_info(m_native_path, current, error)) {
        throw exception_io_data(error.c_str());
    }
    const std::vector<Ea3Frame> frames = frames_from_file_info(current.frames, p_info);
    if (!rewrite_oma_tag(m_native_path, frames, error)) {
        throw exception_io_data(error.c_str());
    }
    refresh_info();
}

void input_atrac::remove_tags(abort_callback& p_abort) {
    (void)p_abort;
    std::string error;
    if (!rewrite_oma_tag(m_native_path, {}, error)) {
        throw exception_io_data(error.c_str());
    }
    refresh_info();
}

void input_atrac::refresh_info() {
    std::string error;
    OmaInfo fresh;
    if (parse_oma_info(m_native_path, fresh, error)) {
        m_info = std::move(fresh);
    }
}

bool input_atrac::g_is_our_content_type(const char* p_content_type) {
    if (p_content_type == nullptr) {
        return false;
    }
    const std::string type = lowercase_ascii(p_content_type);
    return type == "audio/x-oma" || type == "audio/oma" ||
           type == "audio/atrac3" || type == "application/vnd.oma.drm.content";
}

bool input_atrac::g_is_our_path(const char* p_path, const char* p_extension) {
    (void)p_path;
    return is_supported_extension(p_extension);
}

const char* input_atrac::g_get_name() { return "ATRAC3 OMA input"; }

GUID input_atrac::g_get_guid() { return kComponentGuid; }

bool input_atrac::g_fallback_is_our_payload(const void* bytes, std::size_t bytes_avail,
                                            t_filesize bytes_whole) {
    (void)bytes_whole;
    const auto* data = static_cast<const std::uint8_t*>(bytes);
    if (data == nullptr) {
        return false;
    }
    if (bytes_avail >= 8 && std::memcmp(data, "EA3\x01\x00\x60\xff\xff", 8) == 0) {
        return true;
    }
    if (bytes_avail >= 6 &&
        ((std::memcmp(data, "ea3", 3) == 0) || (std::memcmp(data, "ID3", 3) == 0)) &&
        data[3] == 0x03 && data[4] == 0x00 && data[5] == 0x00) {
        return true;
    }
    return false;
}

}  // namespace atrac_plugin
