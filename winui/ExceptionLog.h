#pragma once

#include "DailyLogs.h"
#include <atomic>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <iterator>

namespace ExceptionLog
{
    inline std::wstring const* LogDirectory = nullptr;
    inline std::atomic<wchar_t const*> StartupStage{ L"initializing" };

    // 启动阶段使用生命周期覆盖整个进程的字符串。
    inline void SetStage(wchar_t const* stage) noexcept
    {
        StartupStage.store(stage, std::memory_order_relaxed);
    }

    // 仅使用预先准备的目录、固定缓冲区和 Win32 API；不获取拦截日志锁。
    inline void Write(wchar_t const* type, DWORD code, std::wstring_view message = {}) noexcept
    {
        auto directory = LogDirectory;
        if (!directory || !DailyLogs::EnsureDirectory(*directory)) return;

        SYSTEMTIME time{};
        ::GetLocalTime(&time);
        wchar_t date[11]{};
        DailyLogs::FormatDay(DailyLogs::DateKey(time), date);

        // 不在原生异常处理线程的栈上分配长路径缓冲区。
        static thread_local wchar_t path[32768];
        if (directory->size() + std::size(DailyLogs::DiagnosticPrefix) + 15 >= std::size(path)) return;
        int pathLength = ::swprintf_s(path, L"%ls\\%ls%ls.log", directory->c_str(), DailyLogs::DiagnosticPrefix, date);
        if (pathLength <= 0) return;
        auto attrs = ::GetFileAttributesW(path);
        if (attrs != INVALID_FILE_ATTRIBUTES && !DailyLogs::IsRegularFile(attrs)) return;

        wchar_t line[640]{};
        int length = ::swprintf_s(line, L"[%ls %02d:%02d:%02d] type=%ls code=0x%08lX thread=%lu stage=%ls",
            date, time.wHour, time.wMinute, time.wSecond, type, code, ::GetCurrentThreadId(),
            StartupStage.load(std::memory_order_relaxed));
        if (length <= 0) return;

        size_t offset = static_cast<size_t>(length);
        if (!message.empty())
        {
            line[offset++] = L' ';
            for (wchar_t ch : message)
            {
                if (offset + 2 >= std::size(line)) break;
                line[offset++] = ch == L'\r' || ch == L'\n' ? L' ' : ch;
            }
        }
        line[offset++] = L'\r';
        line[offset++] = L'\n';
        char utf8[sizeof(line) * 2]{};
        int bytes = ::WideCharToMultiByte(CP_UTF8, 0, line, static_cast<int>(offset),
            utf8, static_cast<int>(sizeof(utf8)), nullptr, nullptr);
        if (bytes <= 0) return;

        HANDLE file = ::CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        BY_HANDLE_FILE_INFORMATION info{};
        if (::GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
            DailyLogs::IsRegularFile(info.dwFileAttributes)) {
            DWORD wrote{};
            ::WriteFile(file, utf8, static_cast<DWORD>(bytes), &wrote, nullptr);
        }
        ::CloseHandle(file);
    }

    [[noreturn]] inline void Exit() noexcept
    {
        ::TerminateProcess(::GetCurrentProcess(), EXIT_FAILURE);
        std::_Exit(EXIT_FAILURE);
    }

    [[noreturn]] inline void Fatal(wchar_t const* type, DWORD code, std::wstring_view message = {}) noexcept
    {
        Write(type, code, message);
        Exit();
    }

    inline LONG WINAPI OnNativeException(EXCEPTION_POINTERS* info) noexcept
    {
        auto const* record = info ? info->ExceptionRecord : nullptr;
        if (!record) Fatal(L"SEH", 0);

        auto instruction = reinterpret_cast<unsigned long long>(record->ExceptionAddress);
        wchar_t details[384]{};
        MEMORY_BASIC_INFORMATION memory{};
        int length;
        if (::VirtualQuery(record->ExceptionAddress, &memory, sizeof(memory)) && memory.Type == MEM_IMAGE)
        {
            wchar_t modulePath[MAX_PATH]{};
            auto module = static_cast<HMODULE>(memory.AllocationBase);
            auto count = ::GetModuleFileNameW(module, modulePath, static_cast<DWORD>(std::size(modulePath)));
            wchar_t const* name = L"unknown";
            if (count && count < std::size(modulePath))
            {
                auto separator = std::wcsrchr(modulePath, L'\\');
                name = separator ? separator + 1 : modulePath;
            }
            auto offset = instruction - reinterpret_cast<unsigned long long>(memory.AllocationBase);
            length = ::swprintf_s(details, L"instruction=0x%llX module=%ls offset=0x%llX", instruction, name, offset);
        }
        else
        {
            length = ::swprintf_s(details, L"instruction=0x%llX module=unknown", instruction);
        }

        if (length > 0 && record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2)
        {
            wchar_t const* access = L"unknown";
            switch (record->ExceptionInformation[0])
            {
            case 0: access = L"read"; break;
            case 1: access = L"write"; break;
            case 8: access = L"execute"; break;
            }
            ::swprintf_s(details + length, std::size(details) - length, L" access=%ls target=0x%llX",
                access, static_cast<unsigned long long>(record->ExceptionInformation[1]));
        }

        Fatal(L"SEH", record->ExceptionCode, details);
    }

    inline void OnCppTerminate() noexcept
    {
        wchar_t message[256]{};
        int length = 0;
        if (auto exception = std::current_exception())
        {
            try { std::rethrow_exception(exception); }
            catch (std::exception const& error)
            {
                char const* text = error.what();
                int count = static_cast<int>(::strnlen_s(text, std::size(message) - 1));
                length = ::MultiByteToWideChar(CP_ACP, 0, text, count, message, static_cast<int>(std::size(message)));
            }
            catch (...) {}
        }
        Fatal(L"C++", 0xE06D7363u, { message, static_cast<size_t>(length) });
    }

    inline void Install() noexcept
    {
        try
        {
            LogDirectory = &DailyLogs::Directory();
            DailyLogs::EnsureDirectory(*LogDirectory);
        }
        catch (...) { /* 初始化失败也保留静默退出行为。 */ }
        ::SetUnhandledExceptionFilter(OnNativeException);
        std::set_terminate(OnCppTerminate);
    }
}
