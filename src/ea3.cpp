#include "ea3.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <sstream>

namespace atrac_plugin {
namespace {

constexpr std::uint8_t kPngSignature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
constexpr std::uint8_t kPngIend[8] = {'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
constexpr std::uint8_t kJpegSoi[3] = {0xff, 0xd8, 0xff};
constexpr std::uint8_t kEa3Magic[3] = {'e', 'a', '3'};
constexpr std::uint8_t kId3Magic[3] = {'I', 'D', '3'};
constexpr std::uint8_t kAudioMagic[8] = {'E', 'A', '3', 0x01, 0x00, 0x60, 0xff, 0xff};
constexpr std::uint64_t kMaxTagBytes = 0x0fffffffULL;
constexpr std::uint32_t kHeaderBytes = 96;
constexpr std::uint32_t kSampleRate = 44100;
constexpr std::uint32_t kChannels = 2;
constexpr std::uint32_t kBitsPerSample = 16;
constexpr std::uint64_t kStartupBytes = 368ULL * 4ULL;

bool starts_with(const std::vector<std::uint8_t>& bytes, const std::uint8_t* prefix,
                 std::size_t count) {
    return bytes.size() >= count && std::memcmp(bytes.data(), prefix, count) == 0;
}

bool read_exact(HANDLE file, void* buffer, std::size_t bytes, std::string& error) {
    auto* cursor = static_cast<std::uint8_t*>(buffer);
    std::size_t remaining = bytes;
    while (remaining != 0) {
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(remaining, 0x7fffffff));
        DWORD got = 0;
        if (!ReadFile(file, cursor, request, &got, nullptr)) {
            error = "cannot read OMA file (Win32 error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (got == 0) {
            error = "unexpected end of OMA file";
            return false;
        }
        cursor += got;
        remaining -= got;
    }
    return true;
}

bool write_exact(HANDLE file, const void* buffer, std::size_t bytes, std::string& error) {
    const auto* cursor = static_cast<const std::uint8_t*>(buffer);
    std::size_t remaining = bytes;
    while (remaining != 0) {
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(remaining, 0x7fffffff));
        DWORD written = 0;
        if (!WriteFile(file, cursor, request, &written, nullptr) || written == 0) {
            error = "cannot write OMA file (Win32 error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        cursor += written;
        remaining -= written;
    }
    return true;
}

bool seek_file(HANDLE file, std::uint64_t offset, std::string& error) {
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, position, nullptr, FILE_BEGIN)) {
        error = "cannot seek OMA file (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    return true;
}

bool sync_decode(const std::uint8_t* bytes, std::size_t& value, std::string& error) {
    if ((bytes[0] | bytes[1] | bytes[2] | bytes[3]) & 0x80) {
        error = "invalid syncsafe tag size";
        return false;
    }
    value = (static_cast<std::size_t>(bytes[0]) << 21) |
            (static_cast<std::size_t>(bytes[1]) << 14) |
            (static_cast<std::size_t>(bytes[2]) << 7) |
            static_cast<std::size_t>(bytes[3]);
    return true;
}

std::array<std::uint8_t, 4> sync_encode(std::uint64_t value) {
    return {static_cast<std::uint8_t>((value >> 21) & 0x7f),
            static_cast<std::uint8_t>((value >> 14) & 0x7f),
            static_cast<std::uint8_t>((value >> 7) & 0x7f),
            static_cast<std::uint8_t>(value & 0x7f)};
}

bool is_frame_id(const std::uint8_t* bytes) {
    for (int index = 0; index < 4; ++index) {
        const std::uint8_t value = bytes[index];
        if (!((value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9'))) {
            return false;
        }
    }
    return true;
}

bool parse_frames(const std::vector<std::uint8_t>& tag, std::vector<Ea3Frame>& frames,
                  std::string& error) {
    frames.clear();
    if (tag.size() < 10) {
        error = "truncated EA3/ID3 tag header";
        return false;
    }
    const bool supported_magic = std::memcmp(tag.data(), kEa3Magic, 3) == 0 ||
                                 std::memcmp(tag.data(), kId3Magic, 3) == 0;
    if (!supported_magic || tag[3] != 0x03 || tag[4] != 0x00 || tag[5] != 0x00) {
        error = "only unflagged EA3/ID3 v2.3 tags are supported";
        return false;
    }
    std::size_t declared_size = 0;
    if (!sync_decode(tag.data() + 6, declared_size, error)) {
        return false;
    }
    const std::size_t end = 10 + declared_size;
    if (end > tag.size()) {
        error = "truncated EA3/ID3 tag";
        return false;
    }
    std::size_t position = 10;
    while (position < end) {
        if (tag[position] == 0) {
            if (std::any_of(tag.begin() + static_cast<std::ptrdiff_t>(position),
                            tag.begin() + static_cast<std::ptrdiff_t>(end),
                            [](std::uint8_t value) { return value != 0; })) {
                error = "nonzero bytes inside tag padding";
                return false;
            }
            break;
        }
        if (position + 10 > end || !is_frame_id(tag.data() + position)) {
            error = "invalid EA3/ID3 frame header";
            return false;
        }
        const std::uint32_t size = (static_cast<std::uint32_t>(tag[position + 4]) << 24) |
                                   (static_cast<std::uint32_t>(tag[position + 5]) << 16) |
                                   (static_cast<std::uint32_t>(tag[position + 6]) << 8) |
                                   static_cast<std::uint32_t>(tag[position + 7]);
        const std::size_t next = position + 10 + size;
        if (size == 0 || next > end) {
            error = "invalid EA3/ID3 frame size";
            return false;
        }
        Ea3Frame frame;
        frame.id.assign(reinterpret_cast<const char*>(tag.data() + position), 4);
        frame.flags = static_cast<std::uint16_t>((tag[position + 8] << 8) | tag[position + 9]);
        frame.data.assign(tag.begin() + static_cast<std::ptrdiff_t>(position + 10),
                          tag.begin() + static_cast<std::ptrdiff_t>(next));
        frames.push_back(std::move(frame));
        position = next;
    }
    return true;
}

std::uint32_t plus_rate_for_frame_bytes(std::uint32_t frame_bytes) {
    static constexpr std::pair<std::uint32_t, std::uint32_t> kTable[] = {
        {32, 192},  {48, 280},  {64, 376},  {96, 560},  {128, 744},
        {160, 936}, {192, 1120}, {256, 1488}, {320, 1864}, {352, 2048},
    };
    for (const auto& item : kTable) {
        if (item.second == frame_bytes) {
            return item.first;
        }
    }
    return 0;
}

bool is_plus_frame_bytes(std::uint32_t frame_bytes) {
    return plus_rate_for_frame_bytes(frame_bytes) != 0;
}

bool decode_audio_header(const std::array<std::uint8_t, 96>& header, OmaInfo& info,
                         std::string& error) {
    if (std::memcmp(header.data(), kAudioMagic, sizeof(kAudioMagic)) != 0) {
        error = "expected an unencrypted 96-byte EA3 v1 audio header";
        return false;
    }
    const std::uint8_t* parameters = header.data() + 32;
    if (parameters[0] == 0x00 && parameters[1] == 0x00 && parameters[2] == 0x20 &&
        parameters[3] == 0x30) {
        info.codec = Codec::lp2;
        info.frame_bytes = 384;
        info.bitrate_kbps = 132;
    } else if (parameters[0] == 0x00 && parameters[1] == 0x02 && parameters[2] == 0x20 &&
               parameters[3] == 0x18) {
        info.codec = Codec::lp4;
        info.frame_bytes = 192;
        info.bitrate_kbps = 66;
    } else if (parameters[0] == 1) {
        const std::uint32_t profile = (static_cast<std::uint32_t>(parameters[1]) << 16) |
                                      (static_cast<std::uint32_t>(parameters[2]) << 8) |
                                      static_cast<std::uint32_t>(parameters[3]);
        info.frame_bytes = ((profile & 1023U) + 1U) * 8U;
        if ((profile >> 10) != 10U || !is_plus_frame_bytes(info.frame_bytes)) {
            error = "unsupported ATRAC3plus profile";
            return false;
        }
        info.codec = Codec::plus;
        info.bitrate_kbps = plus_rate_for_frame_bytes(info.frame_bytes);
    } else {
        std::ostringstream message;
        message << "unsupported EA3 codec profile " << std::hex << std::uppercase
                << static_cast<unsigned>(parameters[0]) << ' '
                << static_cast<unsigned>(parameters[1]) << ' '
                << static_cast<unsigned>(parameters[2]) << ' '
                << static_cast<unsigned>(parameters[3]);
        error = message.str();
        return false;
    }
    info.sample_rate = kSampleRate;
    info.channels = kChannels;
    info.bits_per_sample = kBitsPerSample;
    return true;
}

void calculate_audio_length(OmaInfo& info, std::uint64_t audio_bytes, std::string& error) {
    if (audio_bytes < kHeaderBytes) {
        error = "EA3 audio header is truncated";
        return;
    }
    const std::uint64_t payload_bytes = audio_bytes - kHeaderBytes;
    if (info.frame_bytes == 0 || payload_bytes % info.frame_bytes != 0) {
        error = "incomplete compressed ATRAC frame";
        return;
    }
    info.frame_count = payload_bytes / info.frame_bytes;
    if (info.codec == Codec::lp2 || info.codec == Codec::lp4) {
        info.pcm_bytes = info.frame_count > 0 ? (info.frame_count - 1) * 1024ULL * 4ULL : 0;
    } else {
        const std::uint64_t emitted =
            info.frame_count > 0 ? (info.frame_count - 1) * 8192ULL : 0;
        info.pcm_bytes = emitted > kStartupBytes ? emitted - kStartupBytes : 0;
    }
    const double bytes_per_second =
        static_cast<double>(info.sample_rate) * info.channels * (info.bits_per_sample / 8.0);
    info.duration_seconds = info.pcm_bytes / bytes_per_second;
}

bool write_whole_file(HANDLE destination, HANDLE source, std::string& error) {
    std::vector<std::uint8_t> buffer(1024 * 1024);
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(source, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr)) {
            error = "cannot read temporary OMA payload (Win32 error " +
                    std::to_string(GetLastError()) + ")";
            return false;
        }
        if (got == 0) {
            return true;
        }
        if (!write_exact(destination, buffer.data(), got, error)) {
            return false;
        }
    }
}

bool overwrite_in_place(const std::wstring& path, const std::wstring& temp_path,
                        std::string& error) {
    HANDLE target = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (target == INVALID_HANDLE_VALUE) {
        error = "cannot reopen OMA file for in-place tag update (Win32 error " +
                std::to_string(GetLastError()) + ")";
        return false;
    }
    HANDLE source = CreateFileW(temp_path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (source == INVALID_HANDLE_VALUE) {
        error = "cannot reopen temporary OMA file (Win32 error " +
                std::to_string(GetLastError()) + ")";
        CloseHandle(target);
        return false;
    }
    bool ok = seek_file(target, 0, error) && write_whole_file(target, source, error);
    if (ok && !SetEndOfFile(target)) {
        error = "cannot truncate OMA file after in-place update (Win32 error " +
                std::to_string(GetLastError()) + ")";
        ok = false;
    }
    if (ok && !FlushFileBuffers(target)) {
        error = "cannot flush OMA file after in-place update (Win32 error " +
                std::to_string(GetLastError()) + ")";
        ok = false;
    }
    CloseHandle(source);
    CloseHandle(target);
    if (ok) {
        DeleteFileW(temp_path.c_str());
    }
    return ok;
}

}  // namespace

const char* OmaInfo::codec_name() const {
    switch (codec) {
        case Codec::lp2:
        case Codec::lp4:
            return "ATRAC3";
        case Codec::plus:
            return "ATRAC3plus";
    }
    return "ATRAC";
}

const char* OmaInfo::profile_name() const {
    switch (codec) {
        case Codec::lp2:
            return "LP2";
        case Codec::lp4:
            return "LP4";
        case Codec::plus:
            return "ATRAC3plus";
    }
    return "unknown";
}

bool parse_oma_info(const std::wstring& path, OmaInfo& out, std::string& error) {
    out = OmaInfo{};
    error.clear();

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot open OMA file (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }

    struct FileCloser {
        HANDLE handle;
        ~FileCloser() {
            if (handle != INVALID_HANDLE_VALUE) {
                CloseHandle(handle);
            }
        }
    } closer{file};

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0) {
        error = "cannot query OMA file size (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    out.file_size = static_cast<std::uint64_t>(size.QuadPart);
    if (out.file_size < 10) {
        error = "file is too small to be an EA3/OMA file";
        return false;
    }

    std::array<std::uint8_t, 10> prefix{};
    if (!read_exact(file, prefix.data(), prefix.size(), error)) {
        return false;
    }
    std::uint64_t audio_offset = 0;
    const bool has_tag = std::memcmp(prefix.data(), kEa3Magic, 3) == 0 ||
                         std::memcmp(prefix.data(), kId3Magic, 3) == 0;
    if (has_tag) {
        if (prefix[3] != 0x03 || prefix[4] != 0x00 || prefix[5] != 0x00) {
            error = "only unflagged EA3/ID3 v2.3 tags are supported";
            return false;
        }
        std::size_t tag_payload = 0;
        if (!sync_decode(prefix.data() + 6, tag_payload, error)) {
            return false;
        }
        const std::uint64_t tag_total = 10ULL + tag_payload;
        if (tag_total > out.file_size || tag_total > kMaxTagBytes + 10ULL) {
            error = "EA3/ID3 tag extends beyond the end of file";
            return false;
        }
        if (!seek_file(file, 0, error)) {
            return false;
        }
        std::vector<std::uint8_t> tag(static_cast<std::size_t>(tag_total));
        if (!read_exact(file, tag.data(), tag.size(), error)) {
            return false;
        }
        if (!parse_frames(tag, out.frames, error)) {
            return false;
        }
        audio_offset = tag_total;
        out.tag_bytes = static_cast<std::uint32_t>(tag_total);
    }

    if (out.file_size - audio_offset < kHeaderBytes) {
        error = "EA3 audio header is truncated";
        return false;
    }
    if (!seek_file(file, audio_offset, error)) {
        return false;
    }
    if (!read_exact(file, out.audio_header.data(), out.audio_header.size(), error)) {
        return false;
    }
    if (!decode_audio_header(out.audio_header, out, error)) {
        return false;
    }
    calculate_audio_length(out, out.file_size - audio_offset, error);
    return error.empty();
}

std::optional<Ea3Picture> picture_from_frame(const Ea3Frame& frame, std::size_t index) {
    if (frame.id != "APIC" || frame.data.size() < 4 || frame.flags != 0) {
        return std::nullopt;
    }
    const std::uint8_t encoding = frame.data[0];
    const auto mime_end = std::find(frame.data.begin() + 1, frame.data.end(), 0);
    if (mime_end == frame.data.end()) {
        return std::nullopt;
    }
    const std::size_t mime_size = static_cast<std::size_t>(mime_end - (frame.data.begin() + 1));
    const std::size_t kind_pos = 1 + mime_size + 1;
    if (kind_pos >= frame.data.size()) {
        return std::nullopt;
    }

    const std::size_t description_start = kind_pos + 1;
    std::vector<std::uint8_t> description_bytes;
    std::size_t data_start = description_start;
    if (encoding == 0 || encoding == 3) {
        const auto end = std::find(frame.data.begin() + static_cast<std::ptrdiff_t>(description_start),
                                   frame.data.end(), 0);
        if (end == frame.data.end()) {
            return std::nullopt;
        }
        data_start = static_cast<std::size_t>(end - frame.data.begin()) + 1;
        description_bytes.assign(frame.data.begin() + static_cast<std::ptrdiff_t>(description_start), end);
    } else if (encoding == 1 || encoding == 2) {
        bool terminated = false;
        for (std::size_t position = description_start; position + 1 < frame.data.size(); position += 2) {
            if (frame.data[position] == 0 && frame.data[position + 1] == 0) {
                description_bytes.assign(frame.data.begin() + static_cast<std::ptrdiff_t>(description_start),
                                         frame.data.begin() + static_cast<std::ptrdiff_t>(position));
                data_start = position + 2;
                terminated = true;
                break;
            }
        }
        if (!terminated) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }
    if (data_start >= frame.data.size()) {
        return std::nullopt;
    }

    Ea3Picture picture;
    picture.mime.assign(reinterpret_cast<const char*>(frame.data.data() + 1), mime_size);
    picture.kind = frame.data[kind_pos];
    picture.data.assign(frame.data.begin() + static_cast<std::ptrdiff_t>(data_start), frame.data.end());
    picture.frame_index = index;
    if (!decode_text(encoding, description_bytes, picture.description)) {
        picture.description.clear();
    }
    return picture;
}

std::vector<Ea3Picture> pictures_from_frames(const std::vector<Ea3Frame>& frames) {
    std::vector<Ea3Picture> out;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        if (frames[index].id == "APIC") {
            if (auto picture = picture_from_frame(frames[index], index)) {
                out.push_back(std::move(*picture));
            }
        }
    }
    return out;
}

bool decode_text(std::uint8_t encoding, const std::vector<std::uint8_t>& bytes, std::string& out) {
    out.clear();
    if (encoding == 0) {
        for (std::uint8_t value : bytes) {
            if (value < 0x80) {
                out.push_back(static_cast<char>(value));
            } else {
                out.push_back(static_cast<char>(0xc0 | (value >> 6)));
                out.push_back(static_cast<char>(0x80 | (value & 0x3f)));
            }
        }
        return true;
    }
    if (encoding == 3) {
        out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return true;
    }
    if (encoding != 1 && encoding != 2) {
        return false;
    }

    bool little_endian = false;
    std::size_t start = 0;
    if (encoding == 1) {
        if (bytes.size() < 2) {
            return bytes.empty();
        }
        if (bytes[0] == 0xff && bytes[1] == 0xfe) {
            little_endian = true;
            start = 2;
        } else if (bytes[0] == 0xfe && bytes[1] == 0xff) {
            start = 2;
        } else {
            return false;
        }
    }
    if ((bytes.size() - start) % 2 != 0) {
        return false;
    }
    std::wstring wide;
    wide.reserve((bytes.size() - start) / 2);
    for (std::size_t position = start; position + 1 < bytes.size(); position += 2) {
        const std::uint16_t unit = little_endian
                                       ? static_cast<std::uint16_t>(bytes[position] | (bytes[position + 1] << 8))
                                       : static_cast<std::uint16_t>((bytes[position] << 8) | bytes[position + 1]);
        wide.push_back(static_cast<wchar_t>(unit));
    }
    out = utf8_from_wide(wide);
    return true;
}

bool text_entries_from_frame(const Ea3Frame& frame, std::vector<TextEntry>& out) {
    out.clear();
    if (frame.data.empty()) {
        return false;
    }
    const std::uint8_t encoding = frame.data[0];
    std::vector<std::uint8_t> payload(frame.data.begin() + 1, frame.data.end());

    auto split_units = [encoding](const std::vector<std::uint8_t>& bytes) {
        std::vector<std::vector<std::uint8_t>> values;
        const std::size_t unit = (encoding == 1 || encoding == 2) ? 2 : 1;
        std::size_t start = 0;
        for (std::size_t position = 0; position + unit <= bytes.size(); position += unit) {
            bool terminator = true;
            for (std::size_t index = 0; index < unit; ++index) {
                terminator = terminator && bytes[position + index] == 0;
            }
            if (terminator) {
                values.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(start),
                                    bytes.begin() + static_cast<std::ptrdiff_t>(position));
                start = position + unit;
                position = start - unit;
            }
        }
        if (start < bytes.size()) {
            values.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(start), bytes.end());
        }
        if (values.empty() && !bytes.empty()) {
            values.push_back(bytes);
        }
        return values;
    };

    if (frame.id == "COMM" || frame.id == "USLT") {
        if (payload.size() < 4) {
            return false;
        }
        const std::size_t unit = (encoding == 1 || encoding == 2) ? 2 : 1;
        std::size_t separator = std::numeric_limits<std::size_t>::max();
        for (std::size_t position = 3; position + unit <= payload.size(); position += unit) {
            bool terminator = true;
            for (std::size_t index = 0; index < unit; ++index) {
                terminator = terminator && payload[position + index] == 0;
            }
            if (terminator) {
                separator = position;
                break;
            }
        }
        if (separator == std::numeric_limits<std::size_t>::max()) {
            return false;
        }
        std::vector<std::uint8_t> content(
            payload.begin() + static_cast<std::ptrdiff_t>(separator + unit), payload.end());
        std::string value;
        if (!decode_text(encoding, content, value)) {
            return false;
        }
        if (!value.empty() && value.back() == '\0') {
            value.pop_back();
        }
        out.push_back({frame.id == "COMM" ? "comment" : "lyrics", value});
        return true;
    }

    if (frame.id == "TXXX") {
        const std::size_t unit = (encoding == 1 || encoding == 2) ? 2 : 1;
        std::size_t separator = std::numeric_limits<std::size_t>::max();
        for (std::size_t position = 0; position + unit <= payload.size(); position += unit) {
            bool terminator = true;
            for (std::size_t index = 0; index < unit; ++index) {
                terminator = terminator && payload[position + index] == 0;
            }
            if (terminator) {
                separator = position;
                break;
            }
        }
        if (separator == std::numeric_limits<std::size_t>::max()) {
            return false;
        }
        std::vector<std::uint8_t> name_bytes(payload.begin(),
                                             payload.begin() + static_cast<std::ptrdiff_t>(separator));
        std::vector<std::uint8_t> value_bytes(
            payload.begin() + static_cast<std::ptrdiff_t>(separator + unit), payload.end());
        std::string name;
        std::string value;
        if (!decode_text(encoding, name_bytes, name) || !decode_text(encoding, value_bytes, value)) {
            return false;
        }
        if (name.empty()) {
            name = "TXXX";
        }
        out.push_back({name, value});
        return true;
    }

    if (frame.id.empty() || frame.id[0] != 'T') {
        return false;
    }
    for (auto& value_bytes : split_units(payload)) {
        std::string value;
        if (!decode_text(encoding, value_bytes, value)) {
            return false;
        }
        if (!value.empty() && value.back() == '\0') {
            value.pop_back();
        }
        out.push_back({frame.id, value});
    }
    return true;
}

Ea3Frame make_text_frame(std::string_view id, std::string_view value) {
    Ea3Frame frame;
    frame.id = std::string(id);
    frame.data.push_back(0x02);
    for (wchar_t unit : wide_from_utf8(std::string(value))) {
        frame.data.push_back(static_cast<std::uint8_t>((unit >> 8) & 0xff));
        frame.data.push_back(static_cast<std::uint8_t>(unit & 0xff));
    }
    return frame;
}

Ea3Frame make_comment_frame(std::string_view value) {
    Ea3Frame frame;
    frame.id = "COMM";
    frame.data = {0x02, 'e', 'n', 'g', 0x00, 0x00};
    for (wchar_t unit : wide_from_utf8(std::string(value))) {
        frame.data.push_back(static_cast<std::uint8_t>((unit >> 8) & 0xff));
        frame.data.push_back(static_cast<std::uint8_t>(unit & 0xff));
    }
    return frame;
}

Ea3Frame make_lyrics_frame(std::string_view value) {
    Ea3Frame frame = make_comment_frame(value);
    frame.id = "USLT";
    return frame;
}

Ea3Frame make_txxx_frame(std::string_view name, std::string_view value) {
    Ea3Frame frame;
    frame.id = "TXXX";
    frame.data.push_back(0x02);
    for (wchar_t unit : wide_from_utf8(std::string(name))) {
        frame.data.push_back(static_cast<std::uint8_t>((unit >> 8) & 0xff));
        frame.data.push_back(static_cast<std::uint8_t>(unit & 0xff));
    }
    frame.data.push_back(0x00);
    frame.data.push_back(0x00);
    for (wchar_t unit : wide_from_utf8(std::string(value))) {
        frame.data.push_back(static_cast<std::uint8_t>((unit >> 8) & 0xff));
        frame.data.push_back(static_cast<std::uint8_t>(unit & 0xff));
    }
    return frame;
}

Ea3Frame make_apic_frame(std::string_view mime, std::uint8_t kind,
                         std::string_view description,
                         const std::vector<std::uint8_t>& image) {
    Ea3Frame frame;
    frame.id = "APIC";

    bool latin1 = true;
    for (unsigned char value : description) {
        if (value >= 0x80) {
            latin1 = false;
            break;
        }
    }
    frame.data.push_back(latin1 ? 0x00 : 0x02);
    frame.data.insert(frame.data.end(), mime.begin(), mime.end());
    frame.data.push_back(0x00);
    frame.data.push_back(kind);
    if (latin1) {
        frame.data.insert(frame.data.end(), description.begin(), description.end());
        frame.data.push_back(0x00);
    } else {
        for (wchar_t unit : wide_from_utf8(std::string(description))) {
            frame.data.push_back(static_cast<std::uint8_t>((unit >> 8) & 0xff));
            frame.data.push_back(static_cast<std::uint8_t>(unit & 0xff));
        }
        frame.data.push_back(0x00);
        frame.data.push_back(0x00);
    }
    frame.data.insert(frame.data.end(), image.begin(), image.end());
    return frame;
}

bool serialize_tag(const std::vector<Ea3Frame>& frames, std::vector<std::uint8_t>& out,
                   std::string& error) {
    out.clear();
    error.clear();
    if (frames.empty()) {
        return true;
    }
    std::vector<std::uint8_t> body;
    for (const Ea3Frame& frame : frames) {
        if (frame.id.size() != 4 || !is_frame_id(reinterpret_cast<const std::uint8_t*>(frame.id.data()))) {
            error = "invalid EA3/ID3 frame identifier";
            return false;
        }
        if (frame.data.size() > std::numeric_limits<std::uint32_t>::max()) {
            error = "EA3/ID3 frame is too large";
            return false;
        }
        body.insert(body.end(), frame.id.begin(), frame.id.end());
        const std::uint32_t size = static_cast<std::uint32_t>(frame.data.size());
        body.push_back(static_cast<std::uint8_t>(size >> 24));
        body.push_back(static_cast<std::uint8_t>(size >> 16));
        body.push_back(static_cast<std::uint8_t>(size >> 8));
        body.push_back(static_cast<std::uint8_t>(size));
        body.push_back(static_cast<std::uint8_t>(frame.flags >> 8));
        body.push_back(static_cast<std::uint8_t>(frame.flags));
        body.insert(body.end(), frame.data.begin(), frame.data.end());
    }
    if (body.size() + 10 > kMaxTagBytes) {
        error = "EA3/ID3 tag exceeds the syncsafe size limit";
        return false;
    }
    std::uint64_t total = ((body.size() + 10ULL + 1023ULL) / 1024ULL) * 1024ULL;
    total = std::max<std::uint64_t>(3072, total);
    if (total - 10 > kMaxTagBytes) {
        error = "EA3/ID3 tag exceeds the syncsafe size limit";
        return false;
    }
    out.reserve(static_cast<std::size_t>(total));
    out.insert(out.end(), kEa3Magic, kEa3Magic + 3);
    out.push_back(0x03);
    out.push_back(0x00);
    out.push_back(0x00);
    const auto size = sync_encode(total - 10);
    out.insert(out.end(), size.begin(), size.end());
    out.insert(out.end(), body.begin(), body.end());
    out.resize(static_cast<std::size_t>(total), 0);
    return true;
}

bool rewrite_oma_tag(const std::wstring& path, const std::vector<Ea3Frame>& frames,
                     std::string& error) {
    OmaInfo info;
    if (!parse_oma_info(path, info, error)) {
        return false;
    }
    std::vector<std::uint8_t> tag;
    if (!serialize_tag(frames, tag, error)) {
        return false;
    }

    HANDLE source = CreateFileW(path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (source == INVALID_HANDLE_VALUE) {
        error = "cannot open OMA file for tag update (Win32 error " +
                std::to_string(GetLastError()) + ")";
        return false;
    }
    struct SourceCloser {
        HANDLE handle;
        ~SourceCloser() {
            if (handle != INVALID_HANDLE_VALUE) {
                CloseHandle(handle);
            }
        }
    } source_closer{source};

    std::wstring temp_path = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." +
                             std::to_wstring(GetTickCount64());
    HANDLE temp = CreateFileW(temp_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (temp == INVALID_HANDLE_VALUE) {
        error = "cannot create temporary OMA file (Win32 error " +
                std::to_string(GetLastError()) + ")";
        return false;
    }
    struct TempCloser {
        HANDLE handle = INVALID_HANDLE_VALUE;
        const std::wstring* path = nullptr;
        bool keep = false;
        ~TempCloser() {
            if (handle != INVALID_HANDLE_VALUE) {
                CloseHandle(handle);
            }
            if (!keep && path != nullptr) {
                DeleteFileW(path->c_str());
            }
        }
    } temp_closer{temp, &temp_path};

    bool ok = true;
    if (!tag.empty()) {
        ok = write_exact(temp, tag.data(), tag.size(), error);
    }
    if (ok && !seek_file(source, info.tag_bytes, error)) {
        ok = false;
    }
    if (ok) {
        ok = write_whole_file(temp, source, error);
    }
    if (ok && !FlushFileBuffers(temp)) {
        error = "cannot flush temporary OMA file (Win32 error " +
                std::to_string(GetLastError()) + ")";
        ok = false;
    }
    CloseHandle(temp);
    temp_closer.handle = INVALID_HANDLE_VALUE;
    source_closer.handle = INVALID_HANDLE_VALUE;
    CloseHandle(source);

    if (!ok) {
        return false;
    }

    if (ReplaceFileW(path.c_str(), temp_path.c_str(), nullptr,
                     REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_WRITE_THROUGH, nullptr,
                     nullptr)) {
        temp_closer.keep = true;
        return true;
    }
    const DWORD replace_error = GetLastError();
    if (MoveFileExW(temp_path.c_str(), path.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        temp_closer.keep = true;
        return true;
    }
    const DWORD move_error = GetLastError();
    if (overwrite_in_place(path, temp_path, error)) {
        temp_closer.keep = true;
        return true;
    }
    error = "cannot replace OMA file after tag update (ReplaceFile error " +
            std::to_string(replace_error) + ", MoveFileEx error " +
            std::to_string(move_error) + "; " + error + ")";
    return false;
}

std::string utf8_from_wide(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                        out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring wide_from_utf8(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                        out.data(), size);
    return out;
}

bool file_exists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

}  // namespace atrac_plugin
