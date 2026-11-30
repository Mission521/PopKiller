#pragma once

#include "RuleStorage.h"
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace DailyLogs
{
    using Day = std::uint32_t;

    inline constexpr char Utf8Bom[] = "\xEF\xBB\xBF";
    inline constexpr wchar_t BlockPrefix[] = L"blocklog-";
    inline constexpr wchar_t DiagnosticPrefix[] = L"diagnostic-";
    inline std::mutex FileMutex; // 串行化拦截日志写入、清空和日期清理。

    inline Day DateKey(SYSTEMTIME const& time) noexcept
    {
        return time.wYear * 10000u + time.wMonth * 100u + time.wDay;
    }

    inline Day Today() noexcept
    {
        SYSTEMTIME time{};
        ::GetLocalTime(&time);
        return DateKey(time);
    }

    inline void FormatDay(Day day, wchar_t (&date)[11]) noexcept
    {
        ::swprintf_s(date, L"%04u-%02u-%02u", day / 10000, day / 100 % 100, day % 100);
    }

    inline std::wstring const& ProgramDirectory()
    {
        static auto const directory = [] {
            auto path = GetSelfPath();
            auto separator = path.find_last_of(L"\\/");
            if (separator == std::wstring::npos) return std::wstring{};
            path.resize(separator + 1);
            return path;
        }();
        return directory;
    }

    inline std::wstring const& Directory()
    {
        static auto const directory = ProgramDirectory().empty() ? std::wstring{} : ProgramDirectory() + L"logs";
        return directory;
    }

    inline bool EnsureDirectory(std::wstring const& directory) noexcept
    {
        if (directory.empty()) return false;
        auto attrs = ::GetFileAttributesW(directory.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES)
        {
            ::CreateDirectoryW(directory.c_str(), nullptr);
            attrs = ::GetFileAttributesW(directory.c_str());
        }
        return attrs != INVALID_FILE_ATTRIBUTES &&
            (attrs & FILE_ATTRIBUTE_DIRECTORY) && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
    }

    inline std::wstring Path(Day day, bool diagnostic)
    {
        auto const& directory = Directory();
        if (directory.empty()) return {};
        wchar_t date[11]{};
        FormatDay(day, date);
        return directory + L'\\' + (diagnostic ? DiagnosticPrefix : BlockPrefix) + date +
            (diagnostic ? L".log" : L".txt");
    }

    template <typename Char>
    inline Day ParseDay(std::basic_string_view<Char> date)
    {
        if (date.size() != 10 || date[4] != '-' || date[7] != '-') return 0;
        Day key = 0;
        for (size_t i = 0; i < date.size(); ++i)
        {
            if (i == 4 || i == 7) continue;
            if (date[i] < '0' || date[i] > '9') return 0;
            key = key * 10 + (date[i] - '0');
        }
        auto month = key / 100 % 100;
        auto day = key % 100;
        return key >= 10000 && month >= 1 && month <= 12 && day >= 1 && day <= 31 ? key : 0;
    }

    inline Day ManagedFileDay(std::wstring_view name)
    {
        for (auto const& [prefix, extension] : {
            std::pair<std::wstring_view, std::wstring_view>{ BlockPrefix, L".txt" },
            { DiagnosticPrefix, L".log" } })
        {
            if (name.size() == prefix.size() + 10 + extension.size() &&
                name.substr(0, prefix.size()) == prefix && name.substr(prefix.size() + 10) == extension)
            {
                return ParseDay(name.substr(prefix.size(), 10));
            }
        }
        return 0;
    }

    inline bool IsMigrationTemp(std::wstring_view name)
    {
        auto marker = name.rfind(L".tmp.");
        if (marker == std::wstring_view::npos || !ManagedFileDay(name.substr(0, marker))) return false;
        auto threadId = name.substr(marker + 5);
        return !threadId.empty() && threadId.find_first_not_of(L"0123456789") == std::wstring_view::npos;
    }

    inline Day RecordDay(std::string_view line, bool diagnostic)
    {
        if (diagnostic)
        {
            if (line.empty() || line.front() != '[') return 0;
            line.remove_prefix(1);
        }
        if (line.size() < 20 || line[10] != ' ' || line[13] != ':' || line[16] != ':' ||
            line[19] != (diagnostic ? ']' : ' ')) return 0;
        for (size_t digit : { 11u, 12u, 14u, 15u, 17u, 18u })
            if (line[digit] < '0' || line[digit] > '9') return 0;
        return ParseDay(line.substr(0, 10));
    }

    // 旧异常消息可以跨行，续行随带时间戳的记录一起迁移。
    inline std::vector<std::string_view> RecordsOnDay(std::string_view text, Day day, bool diagnostic)
    {
        std::vector<std::string_view> records;
        size_t start = 0;
        Day recordDay = 0;
        auto add = [&](size_t end) {
            if (recordDay != day) return;
            auto record = text.substr(start, end - start);
            auto last = record.find_last_not_of("\r\n");
            if (last != std::string_view::npos) records.push_back(record.substr(0, last + 1));
        };

        for (size_t line = 0; line < text.size();)
        {
            auto next = text.find('\n', line);
            auto end = next == std::string_view::npos ? text.size() : next + 1;
            if (auto parsed = RecordDay(text.substr(line, end - line), diagnostic))
            {
                add(line);
                start = line;
                recordDay = parsed;
            }
            line = end;
        }
        add(text.size());
        return records;
    }

    inline std::string MissingRecords(std::string_view legacy, std::string_view existing, Day day, bool diagnostic)
    {
        std::unordered_map<std::string_view, size_t> written;
        for (auto record : RecordsOnDay(existing, day, diagnostic)) ++written[record];

        std::string missing;
        for (auto record : RecordsOnDay(legacy, day, diagnostic))
        {
            auto& count = written[record];
            if (count) --count;
            else
            {
                missing.append(record);
                missing += "\r\n";
            }
        }
        return missing;
    }

    inline bool IsRegularFile(DWORD attrs) noexcept
    {
        return attrs != INVALID_FILE_ATTRIBUTES &&
            !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    }

    inline void MigrateLegacy(Day today, bool diagnostic)
    {
        auto legacy = ProgramDirectory() + (diagnostic ? L"crash.log" : L"blocklog.txt");
        if (!IsRegularFile(::GetFileAttributesW(legacy.c_str()))) return;

        std::string text;
        if (!PopupBlocker::ReadFileToUtf8String(legacy, text)) return;

        auto destination = Path(today, diagnostic);
        auto attrs = ::GetFileAttributesW(destination.c_str());
        auto error = attrs == INVALID_FILE_ATTRIBUTES ? ::GetLastError() : ERROR_SUCCESS;
        std::string existing;
        if (attrs != INVALID_FILE_ATTRIBUTES)
        {
            if (!IsRegularFile(attrs) || !PopupBlocker::ReadFileToUtf8String(destination, existing)) return;
        }
        else if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return;

        auto missing = MissingRecords(text, existing, today, diagnostic);
        if (!missing.empty())
        {
            // 在新文件完整落盘前保留旧文件。若删除失败，按记录次数去重后可安全重试。
            if (!existing.empty() && existing.back() != '\n') existing += "\r\n";
            auto merged = (diagnostic ? std::string{} : std::string(Utf8Bom)) + missing + existing;
            if (!PopupBlocker::WriteUtf8StringToFile(destination, merged)) return;
        }
        ::DeleteFileW(legacy.c_str());
    }

    inline void Maintain(bool migrateLegacy = false) noexcept
    {
        try
        {
            std::lock_guard lock(FileMutex);
            auto const& directory = Directory();
            if (!EnsureDirectory(directory)) return;

            Day today = Today();
            if (migrateLegacy)
            {
                MigrateLegacy(today, false);
                MigrateLegacy(today, true);
            }

            auto pattern = directory + L"\\*";
            std::wstring path = directory + L'\\';
            auto const prefixLength = path.size();
            path.reserve(prefixLength + MAX_PATH);
            WIN32_FIND_DATAW data{};
            HANDLE entries = ::FindFirstFileW(pattern.c_str(), &data);
            if (entries == INVALID_HANDLE_VALUE) return;
            do
            {
                if (!IsRegularFile(data.dwFileAttributes)) continue;
                auto day = ManagedFileDay(data.cFileName);
                if ((day && day != today) || IsMigrationTemp(data.cFileName))
                {
                    path.resize(prefixLength);
                    path.append(data.cFileName);
                    ::DeleteFileW(path.c_str());
                }
            } while (::FindNextFileW(entries, &data));
            ::FindClose(entries);
        }
        catch (...) { /* 路径或日志出错时，保留可重试的数据并继续运行。 */ }
    }
}
