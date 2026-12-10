#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace atrac_plugin {

enum class Codec {
    lp2,
    lp4,
    plus,
};

struct Ea3Frame {
    std::string id;
    std::uint16_t flags = 0;
    std::vector<std::uint8_t> data;

    bool operator==(const Ea3Frame& other) const {
        return id == other.id && flags == other.flags && data == other.data;
    }
};

struct Ea3Picture {
    std::string mime;
    std::uint8_t kind = 0;
    std::string description;
    std::vector<std::uint8_t> data;
    std::size_t frame_index = 0;
};

struct OmaInfo {
    std::uint64_t file_size = 0;
    std::uint32_t tag_bytes = 0;
    std::vector<Ea3Frame> frames;

    Codec codec = Codec::lp2;
    std::uint32_t frame_bytes = 0;
    std::uint64_t frame_count = 0;
    std::uint32_t bitrate_kbps = 0;
    std::uint32_t sample_rate = 44100;
    std::uint32_t channels = 2;
    std::uint32_t bits_per_sample = 16;
    std::uint64_t pcm_bytes = 0;
    double duration_seconds = 0.0;
    std::array<std::uint8_t, 96> audio_header{};

    const char* codec_name() const;
    const char* profile_name() const;
};

struct TextEntry {
    std::string name;
    std::string value;
};

bool parse_oma_info(const std::wstring& path, OmaInfo& out, std::string& error);

std::vector<Ea3Picture> pictures_from_frames(const std::vector<Ea3Frame>& frames);
std::optional<Ea3Picture> picture_from_frame(const Ea3Frame& frame, std::size_t index);

bool decode_text(std::uint8_t encoding, const std::vector<std::uint8_t>& bytes, std::string& out);
bool text_entries_from_frame(const Ea3Frame& frame, std::vector<TextEntry>& out);

Ea3Frame make_text_frame(std::string_view id, std::string_view value);
Ea3Frame make_comment_frame(std::string_view value);
Ea3Frame make_lyrics_frame(std::string_view value);
Ea3Frame make_txxx_frame(std::string_view name, std::string_view value);
Ea3Frame make_apic_frame(std::string_view mime, std::uint8_t kind,
                         std::string_view description,
                         const std::vector<std::uint8_t>& image);

bool serialize_tag(const std::vector<Ea3Frame>& frames, std::vector<std::uint8_t>& out,
                   std::string& error);
bool rewrite_oma_tag(const std::wstring& path, const std::vector<Ea3Frame>& frames,
                     std::string& error);

std::string utf8_from_wide(const std::wstring& text);
std::wstring wide_from_utf8(const std::string& text);
bool file_exists(const std::wstring& path);

}  // namespace atrac_plugin
