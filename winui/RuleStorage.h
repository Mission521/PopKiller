#pragma once
#include "UserData.h"
#include <atomic>
#include <string>
#include <vector>
#include "RuleTypes.h"
#include "vendor/json.hpp"

namespace PopupBlocker
{
    inline std::wstring RulesPath()
    {
        return UserData::Path(L"rules.json");
    }

    inline std::string WStringToUtf8(std::wstring const& wstr) {
        if (wstr.empty()) return {};
        int need = ::WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
        if (need <= 0) return {};
        std::string str(need, '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), static_cast<int>(wstr.size()), str.data(), need, nullptr, nullptr);
        return str;
    }

    inline std::wstring Utf8ToWString(std::string const& str) {
        if (str.empty()) return {};
        int need = ::MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), nullptr, 0);
        if (need <= 0) return {};
        std::wstring wstr(need, L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), wstr.data(), need);
        return wstr;
    }

    inline bool ReadFileToUtf8String(std::wstring const& p, std::string& out, DWORD share = FILE_SHARE_READ,
        DWORD* error = nullptr) {
        HANDLE hf = ::CreateFileW(p.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (hf == INVALID_HANDLE_VALUE) {
            if (error) *error = ::GetLastError();
            return false;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(hf, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            if (error) *error = ERROR_ACCESS_DENIED;
            ::CloseHandle(hf);
            return false;
        }
        LARGE_INTEGER sz{};
        BOOL sizeOk = ::GetFileSizeEx(hf, &sz);
        if (!sizeOk || sz.QuadPart < 0 || sz.QuadPart > 0x7FFFFFFF) {
            if (error) *error = sizeOk ? ERROR_FILE_TOO_LARGE : ::GetLastError();
            ::CloseHandle(hf);
            return false;
        }
        if (sz.QuadPart == 0) { ::CloseHandle(hf); out.clear(); return true; }
        std::vector<char> buffer(static_cast<size_t>(sz.QuadPart));
        DWORD rd{};
        BOOL readOk = ::ReadFile(hf, buffer.data(), static_cast<DWORD>(buffer.size()), &rd, nullptr);
        if (!readOk || rd == 0 || (!(share & FILE_SHARE_WRITE) && rd != buffer.size())) {
            if (error) *error = readOk ? ERROR_HANDLE_EOF : ::GetLastError();
            ::CloseHandle(hf); return false;
        }
        ::CloseHandle(hf);
        char* data = buffer.data();
        int len = static_cast<int>(rd);
        if (len >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) {
            data += 3; len -= 3;
        }
        out.assign(data, len);
        return true;
    }

    inline bool WriteUtf8StringToFile(std::wstring const& p, std::string const& text, bool replace = true) {
        static std::atomic<unsigned> sequence{};
        std::wstring tmp = p + L".tmp." + std::to_wstring(::GetCurrentProcessId()) +
            L"." + std::to_wstring(::GetTickCount64()) + L"." + std::to_wstring(sequence++);
        HANDLE hf = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (hf == INVALID_HANDLE_VALUE) return false;
        DWORD wr{};
        bool ok = ::WriteFile(hf, text.data(), static_cast<DWORD>(text.size()), &wr, nullptr) &&
            wr == text.size() && ::FlushFileBuffers(hf);
        ::CloseHandle(hf);
        if (!ok) { ::DeleteFileW(tmp.c_str()); return false; }
        if (!::MoveFileExW(tmp.c_str(), p.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0)) {
            ::DeleteFileW(tmp.c_str());
            return false;
        }
        return true;
    }

    // 单个条件：field[:mode]:pattern；类名随机写作 class:random（无 pattern）
    inline bool ParseCondition(std::wstring const& seg, RuleCondition& c)
    {
        size_t a = seg.find(L':');
        if (a == std::wstring::npos) return false;
        std::wstring f_str = seg.substr(0, a);
        if (f_str == L"exe") c.field = RuleField::Exe;
        else if (f_str == L"path") c.field = RuleField::Path;
        else if (f_str == L"title") c.field = RuleField::Title;
        else if (f_str == L"class") c.field = RuleField::Class;
        else return false;

        size_t b = seg.find(L':', a + 1);
        if (b == std::wstring::npos) {
            c.mode = MatchMode::Contains;
            c.pattern = Lower(seg.substr(a + 1));
            return !c.pattern.empty();
        }

        std::wstring m_str = seg.substr(a + 1, b - a - 1);
        if (m_str == L"random") {
            c.mode = MatchMode::RandomClass;
            c.field = RuleField::Class;
            c.pattern.clear();
            return true;
        }
        if (m_str == L"exact") c.mode = MatchMode::Exact;
        else if (m_str == L"wildcard") c.mode = MatchMode::Wildcard;
        else if (m_str == L"contains") c.mode = MatchMode::Contains;
        else c.mode = MatchMode::Exact;   // 未知 mode：取最窄，不放宽为 contains
        c.pattern = Lower(seg.substr(b + 1));
        return !c.pattern.empty();
    }

    // 行格式：B|W:cond[+cond...]；遗留裸格式 field:pattern（单条件、黑名单）
    inline bool ParseRuleLine(std::wstring const& line, Rule& r)
    {
        r.conditions.clear();
        if (line.empty()) return false;

        std::wstring body;
        size_t p1 = line.find(L':');
        if (p1 == std::wstring::npos) return false;
        std::wstring first = line.substr(0, p1);
        if (first == L"B" || first == L"W") {
            r.isWhitelist = (first == L"W");
            body = line.substr(p1 + 1);
        }
        else {
            r.isWhitelist = false;
            body = line;
        }

        size_t start = 0;
        for (;;) {
            size_t plus = body.find(L'+', start);
            std::wstring seg = (plus == std::wstring::npos) ? body.substr(start) : body.substr(start, plus - start);
            RuleCondition c;
            if (!ParseCondition(seg, c)) return false;
            r.conditions.push_back(std::move(c));
            if (plus == std::wstring::npos) break;
            start = plus + 1;
        }
        return !r.conditions.empty();
    }

    // 解析单个条件 JSON；RandomClass 无 pattern
    inline bool ParseRuleConditionJson(nlohmann::json const& cj, RuleCondition& c)
    {
        std::string f = cj.value("field", "exe");
        if (f == "exe") c.field = RuleField::Exe;
        else if (f == "path") c.field = RuleField::Path;
        else if (f == "title") c.field = RuleField::Title;
        else if (f == "class") c.field = RuleField::Class;
        else return false;

        std::string m = cj.value("mode", "contains");
        if (m == "random") {
            c.mode = MatchMode::RandomClass;
            c.field = RuleField::Class;
            c.pattern.clear();
            return true;
        }
        if (m == "exact") c.mode = MatchMode::Exact;
        else if (m == "wildcard") c.mode = MatchMode::Wildcard;
        else if (m == "contains") c.mode = MatchMode::Contains;
        else c.mode = MatchMode::Exact;   // 未知 mode：取最窄
        c.pattern = Lower(Utf8ToWString(cj.value("pattern", "")));
        return !c.pattern.empty();
    }

    inline bool ParseRuleList(nlohmann::json const& j, std::vector<Rule>& out, bool requireAll)
    {
        if (!j.contains("rules") || !j["rules"].is_array()) return false;
        for (auto const& item : j["rules"]) {
            Rule r;
            r.isWhitelist = item.value("list", "B") == "W";
            r.fromCommunity = item.value("source", "") == "community";
            r.enabled = item.value("enabled", true);
            if (auto comment = item.find("comment"); comment != item.end() && comment->is_string())
                r.comment = Utf8ToWString(comment->get_ref<std::string const&>());
            if (item.contains("conditions") && item["conditions"].is_array()) {
                for (auto const& cj : item["conditions"]) {
                    RuleCondition c;
                    if (ParseRuleConditionJson(cj, c)) r.conditions.push_back(std::move(c));
                    else if (requireAll) return false;
                }
            }
            else {
                if (requireAll && item.contains("conditions")) return false;
                RuleCondition c;
                if (ParseRuleConditionJson(item, c)) r.conditions.push_back(std::move(c));
            }
            if (!r.conditions.empty()) out.push_back(std::move(r));
            else if (requireAll) return false;
        }
        return true;
    }

    inline bool ParseRulesFromJsonString(std::string const& utf8_text, std::vector<Rule>& out)
    {
        try { return ParseRuleList(nlohmann::json::parse(utf8_text), out, false); }
        catch (nlohmann::json::exception const&) { return false; }
    }

    enum class RuleFileStatus { Valid, Missing, Invalid, ReadError };

    struct RuleFile
    {
        RuleFileStatus status = RuleFileStatus::Invalid;
        DWORD error{};
        std::string text;
        std::vector<Rule> rules;
        std::vector<std::wstring> removed;
    };

    inline RuleFile ReadRuleFile(std::wstring const& path)
    {
        RuleFile file;
        if (!ReadFileToUtf8String(path, file.text, FILE_SHARE_READ, &file.error)) {
            file.status = file.error == ERROR_FILE_NOT_FOUND || file.error == ERROR_PATH_NOT_FOUND
                ? RuleFileStatus::Missing : RuleFileStatus::ReadError;
            return file;
        }
        try {
            auto j = nlohmann::json::parse(file.text);
            if (!ParseRuleList(j, file.rules, true)) return file;
            if (auto removed = j.find("communityRemoved"); removed != j.end()) {
                if (!removed->is_array()) return file;
                for (auto const& item : *removed) file.removed.push_back(Utf8ToWString(item.get<std::string>()));
            }
            file.status = RuleFileStatus::Valid;
        }
        catch (nlohmann::json::exception const&) {}
        return file;
    }

    inline std::string SerializeRules(std::vector<Rule> const& rules, std::vector<std::wstring> const& removed)
    {
        nlohmann::json j;
        j["version"] = 1;
        j["rules"] = nlohmann::json::array();

        for (auto const& r : rules) {
            nlohmann::json item;
            item["list"] = r.isWhitelist ? "W" : "B";
            // 仅在停用时写出，保持启用规则的文件格式不变
            if (!r.enabled) item["enabled"] = false;

            if (r.conditions.size() <= 1) {
                // 单条件写平铺字段（保持旧格式可读）；空条件按默认 exe/contains 占位
                RuleCondition c = r.conditions.empty() ? RuleCondition{} : r.conditions[0];
                item["field"] = FieldNameA(c.field);
                item["mode"] = ModeNameA(c.mode);
                item["pattern"] = (c.mode == MatchMode::RandomClass) ? "" : WStringToUtf8(c.pattern);
            }
            else {
                item["conditions"] = nlohmann::json::array();
                for (auto const& c : r.conditions) {
                    nlohmann::json cj;
                    cj["field"] = FieldNameA(c.field);
                    cj["mode"] = ModeNameA(c.mode);
                    if (c.mode != MatchMode::RandomClass) cj["pattern"] = WStringToUtf8(c.pattern);
                    item["conditions"].push_back(std::move(cj));
                }
            }
            if (r.fromCommunity) item["source"] = "community";
            if (!r.comment.empty()) item["comment"] = WStringToUtf8(r.comment);

            j["rules"].push_back(std::move(item));
        }

        j["communityRemoved"] = nlohmann::json::array();
        for (auto const& k : removed)
            j["communityRemoved"].push_back(WStringToUtf8(k));

        return j.dump(4);
    }

    inline bool SaveRulesJson(std::vector<Rule> const& rules, std::vector<std::wstring> const& removed)
    {
        return WriteUtf8StringToFile(RulesPath(), SerializeRules(rules, removed));
    }

    // 仅发布完整解析的快照。尝试恢复时不改动 .bak，坏文件另存后才替换主文件。
    inline std::wstring LoadRulesJson(std::wstring const& path, std::vector<Rule>& out,
        std::vector<std::wstring>& removedOut, bool allowDefaults)
    {
        auto file = ReadRuleFile(path);
        if (file.status == RuleFileStatus::ReadError)
            return L"无法读取 rules.json（Windows 错误 " + std::to_wstring(file.error) + L"）。";

        if (file.status != RuleFileStatus::Valid) {
            auto backup = ReadRuleFile(path + L".bak");
            if (backup.status == RuleFileStatus::Valid) {
                const bool replacing = file.status == RuleFileStatus::Invalid;
                if (replacing) {
                    FILETIME now{};
                    ::GetSystemTimeAsFileTime(&now);
                    ULARGE_INTEGER ticks{};
                    ticks.LowPart = now.dwLowDateTime;
                    ticks.HighPart = now.dwHighDateTime;
                    static std::atomic<unsigned> sequence{};
                    auto preserved = path + L".corrupt-" + std::to_wstring(ticks.QuadPart) +
                        L"-" + std::to_wstring(::GetCurrentProcessId()) +
                        L"-" + std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed));
                    if (!::CopyFileW(path.c_str(), preserved.c_str(), TRUE))
                        return L"无法保留损坏的 rules.json（Windows 错误 " + std::to_wstring(::GetLastError()) + L"），已停止恢复。";
                }
                if (!WriteUtf8StringToFile(path, backup.text, replacing))
                    return L"无法从 rules.json.bak 恢复规则。";
                file = std::move(backup);
            }
            else if (allowDefaults && file.status == RuleFileStatus::Missing && backup.status == RuleFileStatus::Missing) {
                for (auto d : { L"B:exe:contains:flashcenter.exe", L"B:exe:contains:minipage.exe",
                                L"B:title:contains:\u70ED\u70B9", L"W:exe:contains:explorer.exe" }) {
                    Rule rule;
                    if (ParseRuleLine(d, rule)) file.rules.push_back(std::move(rule));
                }
                if (!WriteUtf8StringToFile(path, SerializeRules(file.rules, {}), false))
                    return L"无法创建 rules.json。";
            }
            else if (backup.status == RuleFileStatus::ReadError)
                return L"无法读取 rules.json.bak（Windows 错误 " + std::to_wstring(backup.error) + L"）。";
            else
                return file.status == RuleFileStatus::Missing
                    ? L"找不到 rules.json 或有效备份。"
                    : L"rules.json 已损坏或为空，且没有有效备份。";
        }
        out = std::move(file.rules);
        removedOut = std::move(file.removed);
        return {};
    }
}
