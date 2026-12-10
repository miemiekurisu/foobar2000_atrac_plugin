#include "decoder_process.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <SDK/exception_io.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <limits>

namespace atrac_plugin {
namespace {

bool existing_file(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring directory_of(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return {};
    }
    return path.substr(0, slash);
}

void add_parent_candidates(std::vector<std::wstring>& candidates,
                           std::wstring directory) {
    for (int depth = 0; depth < 6 && !directory.empty(); ++depth) {
        candidates.push_back(directory + L"\\atrac3.exe");
        const std::wstring parent = directory_of(directory);
        if (parent == directory) {
            break;
        }
        directory = parent;
    }
}

std::wstring module_path(HMODULE module) {
    std::wstring buffer(32768, L'\0');
    const DWORD length =
        GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    buffer.resize(length);
    return buffer;
}

std::wstring environment_value(const wchar_t* name) {
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetEnvironmentVariableW(name, buffer.data(),
                                                 static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    buffer.resize(length);
    return buffer;
}

void close_if_valid(void*& handle) {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(static_cast<HANDLE>(handle));
    }
    handle = nullptr;
}

std::string win32_error(const char* operation, DWORD code) {
    return std::string(operation) + " (Win32 error " + std::to_string(code) + ")";
}

}  // namespace

std::wstring find_decoder_executable(std::string& error) {
    std::vector<std::wstring> candidates;
    const std::wstring override_path = environment_value(L"ATRAC3_EXE");
    if (!override_path.empty()) {
        candidates.push_back(override_path);
    }

    HMODULE self_module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&find_decoder_executable),
                           &self_module)) {
        const std::wstring self_path = module_path(self_module);
        if (!self_path.empty()) {
            add_parent_candidates(candidates, directory_of(self_path));
        }
    }

    const std::wstring foobar_path = module_path(nullptr);
    if (!foobar_path.empty()) {
        add_parent_candidates(candidates, directory_of(foobar_path));
    }

    std::wstring current(32768, L'\0');
    const DWORD current_length =
        GetCurrentDirectoryW(static_cast<DWORD>(current.size()), current.data());
    if (current_length != 0 && current_length < current.size()) {
        current.resize(current_length);
        candidates.push_back(current + L"\\atrac3.exe");
    }

    const std::wstring search_path = environment_value(L"PATH");
    std::size_t start = 0;
    while (start < search_path.size()) {
        const std::size_t separator = search_path.find(L';', start);
        std::wstring item = search_path.substr(
            start, separator == std::wstring::npos ? std::wstring::npos
                                                   : separator - start);
        if (!item.empty()) {
            if (item.size() >= 2 && item.front() == L'"' && item.back() == L'"') {
                item = item.substr(1, item.size() - 2);
            }
            candidates.push_back(item + L"\\atrac3.exe");
        }
        if (separator == std::wstring::npos) {
            break;
        }
        start = separator + 1;
    }

    for (const std::wstring& candidate : candidates) {
        if (existing_file(candidate)) {
            return candidate;
        }
    }
    error =
        "atrac3.exe was not found. Put it next to foobar2000.exe or this plugin, "
        "or set the ATRAC3_EXE environment variable.";
    return {};
}

DecoderProcess::~DecoderProcess() { stop(); }

bool DecoderProcess::is_running() const {
    return m_process != nullptr && !process_exited();
}

std::uint64_t DecoderProcess::position_bytes() const { return m_position_bytes; }

bool DecoderProcess::process_exited() const {
    if (m_process == nullptr) {
        return true;
    }
    return WaitForSingleObject(static_cast<HANDLE>(m_process), 0) == WAIT_OBJECT_0;
}

void DecoderProcess::check_exit_status() const {
    if (m_process == nullptr) {
        return;
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(static_cast<HANDLE>(m_process), &code)) {
        throw exception_io_data(win32_error("Cannot query atrac3.exe status",
                                            GetLastError())
                                    .c_str());
    }
    if (code != 0) {
        throw exception_io_data(
            ("atrac3.exe decoder failed with exit code " + std::to_string(code)).c_str());
    }
}

void DecoderProcess::stop_locked() {
    void* pipe = m_pipe;
    m_pipe = nullptr;
    if (pipe != nullptr) {
        CloseHandle(static_cast<HANDLE>(pipe));
    }
    if (m_process != nullptr) {
        const HANDLE process = static_cast<HANDLE>(m_process);
        DWORD code = 0;
        if (GetExitCodeProcess(process, &code) && code == STILL_ACTIVE) {
            TerminateProcess(process, 1);
        }
        WaitForSingleObject(process, 2000);
        CloseHandle(process);
        m_process = nullptr;
    }
    m_carry.clear();
    m_position_bytes = 0;
}

void DecoderProcess::stop() { stop_locked(); }

bool DecoderProcess::start(const std::wstring& oma_path, std::string& error) {
    error.clear();
    stop_locked();

    const std::wstring decoder = find_decoder_executable(error);
    if (decoder.empty()) {
        return false;
    }

    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &security, 0)) {
        error = win32_error("Cannot create decoder output pipe", GetLastError());
        return false;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul_input = CreateFileW(L"NUL", GENERIC_READ,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nul_error = CreateFileW(L"NUL", GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul_input == INVALID_HANDLE_VALUE || nul_error == INVALID_HANDLE_VALUE) {
        error = win32_error("Cannot open decoder null handles", GetLastError());
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        if (nul_input != INVALID_HANDLE_VALUE) {
            CloseHandle(nul_input);
        }
        if (nul_error != INVALID_HANDLE_VALUE) {
            CloseHandle(nul_error);
        }
        return false;
    }

    std::wstring command_line = L"\"" + decoder + L"\" --decode \"" + oma_path +
                                L"\" - --raw-pcm --progress off";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nul_input;
    startup.hStdOutput = write_pipe;
    startup.hStdError = nul_error;
    PROCESS_INFORMATION process_info{};

    const BOOL created =
        CreateProcessW(decoder.c_str(), command_line.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr,
                       &startup, &process_info);
    const DWORD create_error = created ? ERROR_SUCCESS : GetLastError();

    CloseHandle(write_pipe);
    CloseHandle(nul_input);
    CloseHandle(nul_error);

    if (!created) {
        CloseHandle(read_pipe);
        error = win32_error("Cannot start atrac3.exe", create_error);
        return false;
    }

    CloseHandle(process_info.hThread);
    m_pipe = read_pipe;
    m_process = process_info.hProcess;
    m_carry.clear();
    return true;
}

bool DecoderProcess::read_pcm(std::vector<std::uint8_t>& out, std::size_t max_bytes,
                              abort_callback& abort) {
    out.clear();
    if (m_pipe == nullptr) {
        throw exception_io_data("ATRAC3 decoder process is not running");
    }
    max_bytes -= max_bytes % 4;
    if (max_bytes == 0) {
        return false;
    }

    std::vector<std::uint8_t> data;
    data.reserve(max_bytes + 3);
    data.insert(data.end(), m_carry.begin(), m_carry.end());
    m_carry.clear();

    const HANDLE pipe = static_cast<HANDLE>(m_pipe);
    bool reached_eof = false;
    std::vector<std::uint8_t> buffer;
    while (data.size() < max_bytes) {
        abort.check();
        const std::size_t wanted = max_bytes - data.size();
        const DWORD request = static_cast<DWORD>(
            std::min<std::size_t>(wanted, static_cast<std::size_t>(0x100000)));
        if (buffer.size() < request) {
            buffer.resize(request);
        }
        DWORD got = 0;
        if (!ReadFile(pipe, buffer.data(), request, &got, nullptr)) {
            const DWORD code = GetLastError();
            if (code == ERROR_BROKEN_PIPE || code == ERROR_HANDLE_EOF) {
                reached_eof = true;
                break;
            }
            throw exception_io_data(
                win32_error("Cannot read decoder output", code).c_str());
        }
        if (got == 0) {
            reached_eof = true;
            break;
        }
        data.insert(data.end(), buffer.begin(),
                    buffer.begin() + static_cast<std::ptrdiff_t>(got));
    }

    const std::size_t usable = data.size() - (data.size() % 4);
    out.assign(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(usable));
    m_carry.assign(data.begin() + static_cast<std::ptrdiff_t>(usable), data.end());
    m_position_bytes += usable;

    if (out.empty() && reached_eof) {
        m_carry.clear();
        check_exit_status();
        return false;
    }
    if (out.empty()) {
        throw exception_io_data("ATRAC3 decoder produced an incomplete PCM frame");
    }
    return true;
}

void DecoderProcess::skip_pcm(std::uint64_t bytes, abort_callback& abort) {
    std::vector<std::uint8_t> buffer;
    while (bytes != 0) {
        const std::size_t request = static_cast<std::size_t>(
            std::min<std::uint64_t>(bytes, 256 * 1024));
        if (!read_pcm(buffer, request, abort)) {
            throw exception_io_data("ATRAC3 decoder ended before the seek target");
        }
        bytes -= std::min<std::uint64_t>(bytes, buffer.size());
    }
}

}  // namespace atrac_plugin
