#include "process_output.hpp"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <mutex>
#include <system_error>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

namespace nane::desktop {
namespace {
using Level = ProcessOutput::Level;
using Lines = std::deque<ProcessOutput::Line>;

struct Close {
    void operator()(HANDLE h) const noexcept { CloseHandle(h); }
};
using Handle = std::unique_ptr<void, Close>;

void check(BOOL ok, const char* operation) {
    if (!ok) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

void append(Lines& lines, std::string_view source, std::string text, Level level) {
    if (lines.size() == 256) lines.pop_front();
    lines.push_back({std::string(source), std::move(text), level});
}

struct Stream {
    Handle read;
    std::string partial;
    bool truncated = false;

    Handle open(bool inherit) {
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, inherit};
        HANDLE in{}, out{};
        check(CreatePipe(&in, &out, &security, 65536), "CreatePipe");
        read.reset(in);
        Handle write(out);
        if (inherit) check(SetHandleInformation(in, HANDLE_FLAG_INHERIT, 0), "SetHandleInformation");
        return write;
    }

    void capture(FILE* file) {
        if (_fileno(file) >= 0) return; // Keep caller-supplied redirection.
        auto write = open(false);
        FILE* stream = nullptr;
        if (freopen_s(&stream, "NUL", "w", file) || !stream)
            throw std::runtime_error("Cannot initialize console output");
        const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(write.get()), _O_BINARY | _O_NOINHERIT);
        if (fd < 0) throw std::runtime_error("Cannot open output pipe");
        std::ignore = write.release(); // The CRT descriptor now owns the handle.
        const int result = _dup2(fd, _fileno(stream));
        _close(fd);
        if (result != 0) throw std::runtime_error("Cannot redirect console output");
        std::setvbuf(stream, nullptr, _IONBF, 0);
    }

    void flush(std::string_view source, bool diagnostic, Lines& lines) {
        if (partial.empty()) return;
        Level level = diagnostic ? Level::error : Level::normal;
        if (partial.starts_with("warning:") || partial.starts_with("Warning:") ||
            partial.starts_with("[Vulkan WARN]")) level = Level::warning;
        if (partial.starts_with("[Vulkan INFO]") || partial.starts_with("[Vulkan VERBOSE]"))
            level = Level::normal;
        if (truncated) {
            // Back up over an incomplete final UTF-8 code point.
            while (!partial.empty() && (static_cast<unsigned char>(partial.back()) & 0xc0) == 0x80)
                partial.pop_back();
            if (!partial.empty() && static_cast<unsigned char>(partial.back()) >= 0xc0) partial.pop_back();
            partial += "...";
        }
        append(lines, source, std::move(partial), level);
        partial.clear();
        truncated = false;
    }

    bool drain(std::string_view source, bool diagnostic, Lines& lines) {
        DWORD available = 0;
        if (!read || !PeekNamedPipe(read.get(), nullptr, 0, nullptr, &available, nullptr) || !available)
            return false;
        std::array<char, 8192> data{};
        DWORD count = 0;
        if (!ReadFile(read.get(), data.data(), std::min<DWORD>(available, sizeof(data)), &count, nullptr))
            return false;
        for (const char c : std::span(data).first(count)) {
            if (c == '\n' || c == '\r') flush(source, diagnostic, lines);
            else if (partial.size() < 4096) partial += c ? c : ' ';
            else truncated = true;
        }
        return count != 0;
    }
};

struct Session {
    std::string source;
    Handle process;
    Stream out, err;
};

void quote(std::wstring& cmd, std::wstring_view arg) {
    if (!cmd.empty()) cmd += L' ';
    cmd += L'"';
    size_t slashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        cmd.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        cmd += c;
        slashes = 0;
    }
    cmd.append(2 * slashes, L'\\');
    cmd += L'"';
}

Session start(std::string_view source, const std::filesystem::path& exe,
              std::span<const std::string> args, const std::filesystem::path& cwd) {
    std::wstring cmd;
    quote(cmd, exe.native());
    for (const auto& arg : args)
        quote(cmd, std::filesystem::path(std::u8string(arg.begin(), arg.end())).native());

    Session session;
    session.source = source;
    auto out = session.out.open(true);
    auto err = session.err.open(true);
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                               OPEN_EXISTING, 0, nullptr);
    check(input != INVALID_HANDLE_VALUE, "Open NUL");
    Handle in(input);
    // Other launcher jobs can have inheritable files or pipes open concurrently.
    std::array handles{in.get(), out.get(), err.get()};
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) throw std::runtime_error("Cannot size child process attributes");
    std::vector<std::byte> storage(bytes);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!list) throw std::runtime_error("Missing child process attributes");
    check(InitializeProcThreadAttributeList(list, 1, 0, &bytes), "InitializeProcThreadAttributeList");
    std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>, decltype(&DeleteProcThreadAttributeList)>
        attributes(list, DeleteProcThreadAttributeList);
    check(UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                    static_cast<void*>(handles.data()), handles.size() * sizeof(HANDLE),
                                    nullptr, nullptr), "Restrict child handles");
    STARTUPINFOEXW info{};
    info.StartupInfo.cb = sizeof(info);
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = in.get();
    info.StartupInfo.hStdOutput = out.get();
    info.StartupInfo.hStdError = err.get();
    info.lpAttributeList = list;
    PROCESS_INFORMATION pi{};
    check(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                         CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                         cwd.empty() ? nullptr : cwd.c_str(), &info.StartupInfo, &pi), "CreateProcessW");
    session.process.reset(pi.hProcess);
    Handle thread(pi.hThread);
    session.source += " " + std::to_string(pi.dwProcessId);
    return session;
}
} // namespace

struct ProcessOutput::State {
    std::mutex mutex;
    std::condition_variable_any wake;
    std::vector<Session> incoming;
    Lines pending;
    std::jthread reader{[this](const std::stop_token& stop) { run(stop); }};

    void add(Session session) {
        std::lock_guard lock(mutex);
        incoming.push_back(std::move(session));
        wake.notify_one();
    }

    void run(const std::stop_token& stop) {
        std::vector<Session> sessions;
        Lines batch;
        bool more = false;
        while (!stop.stop_requested()) {
            {
                std::unique_lock lock(mutex);
                if (sessions.empty())
                    wake.wait(lock, stop, [&] { return !incoming.empty(); });
                else if (!more)
                    wake.wait_for(lock, stop, std::chrono::milliseconds(80), [&] { return !incoming.empty(); });
                for (auto& s : incoming) sessions.push_back(std::move(s));
                incoming.clear();
            }
            more = false;
            std::erase_if(sessions, [&](Session& s) {
                const bool exited = s.process && WaitForSingleObject(s.process.get(), 0) == WAIT_OBJECT_0;
                const bool out = s.out.drain(s.source, false, batch);
                const bool err = s.err.drain(s.source, true, batch);
                if (out || err) {
                    more = true;
                    return false;
                }
                if (!exited) return false;
                s.out.flush(s.source, false, batch);
                s.err.flush(s.source, true, batch);
                DWORD code = 0;
                if (GetExitCodeProcess(s.process.get(), &code))
                    append(batch, s.source, "Exited with code " + std::to_string(code) + ".",
                           code ? Level::error : Level::normal);
                else append(batch, s.source, "Could not read exit code.", Level::warning);
                return true;
            });
            if (batch.empty()) continue;
            bool notify;
            {
                std::lock_guard lock(mutex);
                notify = pending.empty();
                for (auto& line : batch) {
                    if (pending.size() == 256) pending.pop_front();
                    pending.push_back(std::move(line));
                }
                batch.clear();
            }
            if (notify) {
                SDL_Event event{};
                event.type = SDL_EVENT_USER;
                SDL_PushEvent(&event);
            }
        }
    }
};

ProcessOutput::ProcessOutput() : state_(std::make_unique<State>()) {}
ProcessOutput::~ProcessOutput() = default;

void ProcessOutput::capture_launcher() {
    Session local;
    local.source = "Launcher";
    local.out.capture(stdout);
    local.err.capture(stderr);
    if (local.out.read || local.err.read) state_->add(std::move(local));
}

bool ProcessOutput::launch(std::string_view source, const std::filesystem::path& exe,
                           std::span<const std::string> args, const std::filesystem::path& cwd,
                           std::string& error) {
    try {
        state_->add(start(source, exe, args, cwd));
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

std::deque<ProcessOutput::Line> ProcessOutput::take() {
    Lines result;
    std::lock_guard lock(state_->mutex);
    result.swap(state_->pending);
    return result;
}

} // namespace nane::desktop
