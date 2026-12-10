#include "../src/ea3.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using atrac_plugin::Codec;
using atrac_plugin::Ea3Frame;
using atrac_plugin::OmaInfo;
using atrac_plugin::TextEntry;

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    require(static_cast<bool>(stream), "cannot open " + path.string());
    stream.seekg(0, std::ios::end);
    const auto size = stream.tellg();
    require(size >= 0, "cannot query size of " + path.string());
    stream.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        stream.read(reinterpret_cast<char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(stream), "cannot read " + path.string());
    }
    return bytes;
}

bool has_text(const std::vector<TextEntry>& entries, const std::string& name,
              const std::string& value) {
    for (const TextEntry& entry : entries) {
        if (entry.name == name && entry.value == value) {
            return true;
        }
    }
    return false;
}

bool has_nonempty_text(const std::vector<TextEntry>& entries, const std::string& name) {
    for (const TextEntry& entry : entries) {
        if (entry.name == name && !entry.value.empty()) {
            return true;
        }
    }
    return false;
}

std::string join_texts(const std::vector<TextEntry>& entries) {
    std::string out;
    for (const TextEntry& entry : entries) {
        out += entry.name + "=" + entry.value + ";";
    }
    return out;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        require(argc >= 2, "usage: test_ea3 <sample.oma>");
        const std::filesystem::path sample = argv[1];
        const std::filesystem::path temp_dir =
            std::filesystem::temp_directory_path() / "atrac_plugin_test";
        std::filesystem::create_directories(temp_dir);
        const std::wstring stamp = std::to_wstring(GetCurrentProcessId());
        const std::filesystem::path tagged_path = temp_dir / (L"tagged_" + stamp + L".oma");
        const std::filesystem::path stripped_path = temp_dir / (L"stripped_" + stamp + L".oma");

        OmaInfo info;
        std::string error;
        require(atrac_plugin::parse_oma_info(sample.wstring(), info, error),
                "parse sample: " + error);
        std::cout << "file_size=" << info.file_size << "\n"
                  << "tag_bytes=" << info.tag_bytes << "\n"
                  << "codec=" << info.codec_name() << " " << info.profile_name() << "\n"
                  << "frame_bytes=" << info.frame_bytes << "\n"
                  << "frame_count=" << info.frame_count << "\n"
                  << "pcm_bytes=" << info.pcm_bytes << "\n"
                  << "duration=" << info.duration_seconds << "\n"
                  << "frames=" << info.frames.size() << "\n";

        require(info.tag_bytes == 278528, "unexpected tag size");
        require(info.codec == Codec::lp2, "unexpected codec");
        require(info.frame_bytes == 384, "unexpected frame size");
        require(info.frame_count == 12054, "unexpected frame count");
        require(info.pcm_bytes == 49369088, "unexpected PCM size");
        require(std::fabs(info.duration_seconds - 279.87011337868483) < 0.001,
                "unexpected duration");

        std::vector<TextEntry> entries;
        for (const Ea3Frame& frame : info.frames) {
            std::vector<TextEntry> current;
            if (atrac_plugin::text_entries_from_frame(frame, current)) {
                entries.insert(entries.end(), current.begin(), current.end());
            }
        }
        std::cout << "texts=" << join_texts(entries) << "\n";
        require(has_nonempty_text(entries, "TPE1"), "missing TPE1");
        require(has_nonempty_text(entries, "TIT2"), "missing TIT2");
        require(has_nonempty_text(entries, "TALB"), "missing TALB");
        require(has_text(entries, "TYER", "2003"), "missing TYER");
        require(has_text(entries, "TRCK", "15/15"), "missing TRCK");
        require(has_text(entries, "TCON", "Pop"), "missing TCON");

        const auto pictures = atrac_plugin::pictures_from_frames(info.frames);
        require(pictures.size() == 1, "unexpected picture count");
        require(pictures[0].mime == "image/jpeg", "unexpected picture MIME");
        require(pictures[0].kind == 3, "unexpected picture kind");
        require(pictures[0].data.size() == 277453, "unexpected picture size");

        std::filesystem::copy_file(sample, tagged_path,
                                   std::filesystem::copy_options::overwrite_existing);
        std::vector<Ea3Frame> rewritten;
        for (const Ea3Frame& frame : info.frames) {
            if (frame.id != "TIT2" && frame.id != "TPE1" && frame.id != "TALB" &&
                frame.id != "COMM" && frame.id != "USLT") {
                rewritten.push_back(frame);
            }
        }
        rewritten.push_back(atrac_plugin::make_text_frame("TIT2", "测试标题"));
        rewritten.push_back(atrac_plugin::make_text_frame("TPE1", "Test Artist"));
        rewritten.push_back(atrac_plugin::make_text_frame("TALB", "Test Album"));
        rewritten.push_back(atrac_plugin::make_comment_frame("测试评论"));
        rewritten.push_back(atrac_plugin::make_lyrics_frame("第一行\n第二行"));
        require(atrac_plugin::rewrite_oma_tag(tagged_path.wstring(), rewritten, error),
                "rewrite tag: " + error);

        OmaInfo tagged;
        require(atrac_plugin::parse_oma_info(tagged_path.wstring(), tagged, error),
                "parse tagged: " + error);
        require(tagged.frame_count == info.frame_count, "tag rewrite changed frame count");
        require(tagged.pcm_bytes == info.pcm_bytes, "tag rewrite changed PCM size");
        require(tagged.frame_bytes == info.frame_bytes, "tag rewrite changed frame size");
        std::vector<TextEntry> tagged_entries;
        for (const Ea3Frame& frame : tagged.frames) {
            std::vector<TextEntry> current;
            if (atrac_plugin::text_entries_from_frame(frame, current)) {
                tagged_entries.insert(tagged_entries.end(), current.begin(), current.end());
            }
        }
        std::cout << "tagged_texts=" << join_texts(tagged_entries) << "\n";
        require(has_text(tagged_entries, "TIT2", "测试标题"), "new TIT2 not readable");
        require(has_text(tagged_entries, "TPE1", "Test Artist"), "new TPE1 not readable");
        require(has_text(tagged_entries, "TALB", "Test Album"), "new TALB not readable");
        require(has_text(tagged_entries, "comment", "测试评论"), "COMM not readable");
        require(has_text(tagged_entries, "lyrics", "第一行\n第二行"), "USLT not readable");
        const auto tagged_pictures = atrac_plugin::pictures_from_frames(tagged.frames);
        require(tagged_pictures.size() == 1, "tag rewrite lost the picture");
        require(tagged_pictures[0].data == pictures[0].data, "tag rewrite changed picture");

        const auto original_bytes = read_file(sample);
        const auto tagged_bytes = read_file(tagged_path);
        require(tagged_bytes.size() >= info.tag_bytes, "tagged file too small");
        require(original_bytes.size() >= info.tag_bytes, "sample file too small");
        require(std::equal(original_bytes.begin() + static_cast<std::ptrdiff_t>(info.tag_bytes),
                           original_bytes.end(),
                           tagged_bytes.begin() + static_cast<std::ptrdiff_t>(tagged.tag_bytes)),
                "tag rewrite changed the audio payload");

        std::filesystem::copy_file(sample, stripped_path,
                                   std::filesystem::copy_options::overwrite_existing);
        require(atrac_plugin::rewrite_oma_tag(stripped_path.wstring(), {}, error),
                "strip tag: " + error);
        OmaInfo stripped;
        require(atrac_plugin::parse_oma_info(stripped_path.wstring(), stripped, error),
                "parse stripped: " + error);
        require(stripped.tag_bytes == 0, "strip tag left a tag block");
        require(stripped.frame_count == info.frame_count, "strip tag changed frame count");
        const auto stripped_bytes = read_file(stripped_path);
        require(stripped_bytes.size() == original_bytes.size() - info.tag_bytes,
                "strip tag produced unexpected size");
        require(std::equal(stripped_bytes.begin(), stripped_bytes.end(),
                           original_bytes.begin() + static_cast<std::ptrdiff_t>(info.tag_bytes)),
                "strip tag changed the audio payload");

        std::filesystem::remove(tagged_path);
        std::filesystem::remove(stripped_path);
        std::cout << "PASS\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: " << exception.what() << "\n";
        return 1;
    }
}
