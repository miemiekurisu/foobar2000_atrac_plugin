#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <SDK/foobar2000-lite.h>

#include <cstdint>
#include <string>
#include <vector>

namespace atrac_plugin {

std::wstring find_decoder_executable(std::string& error);

class DecoderProcess {
public:
    DecoderProcess() = default;
    ~DecoderProcess();

    DecoderProcess(const DecoderProcess&) = delete;
    DecoderProcess& operator=(const DecoderProcess&) = delete;

    bool start(const std::wstring& oma_path, std::string& error);
    bool read_pcm(std::vector<std::uint8_t>& out, std::size_t max_bytes,
                  abort_callback& abort);
    void skip_pcm(std::uint64_t bytes, abort_callback& abort);
    void stop();
    bool is_running() const;
    std::uint64_t position_bytes() const;

private:
    void stop_locked();
    bool process_exited() const;
    void check_exit_status() const;

    void* m_process = nullptr;
    void* m_pipe = nullptr;
    std::vector<std::uint8_t> m_carry;
    std::uint64_t m_position_bytes = 0;
};

}  // namespace atrac_plugin
