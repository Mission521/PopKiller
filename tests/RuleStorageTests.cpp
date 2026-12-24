// Build with the same flags as BlockConfirmationTests.cpp and run from a disposable directory.
#include "PopupBlocker.h"
#include "LabelStorage.h"
#include "WindowPicker.h"
#include "ReleaseDownload.h"
#include <iostream>
#include <stdexcept>

namespace B = PopupBlocker;

namespace
{
    void Require(bool ok, const char* failure)
    {
        if (!ok) throw std::runtime_error(failure);
    }

    std::string Read(std::wstring const& path)
    {
        std::string text;
        Require(B::ReadFileToUtf8String(path, text), "read fixture");
        return text;
    }

    void Put(std::wstring const& path, std::string const& text)
    {
        Require(B::WriteUtf8StringToFile(path, text), "write fixture");
    }

    void CheckRecovery(std::wstring const& path, std::string const& oldBytes)
    {
        Require(Read(path) == oldBytes && Read(path + L".bak") == oldBytes, "recovery changed backup contents");
        Require(B::Rules.size() == 2 && B::Rules.front().isWhitelist &&
            B::Rules.back().conditions.size() == 2 && !B::Rules.back().enabled &&
            B::Rules.front().comment.empty() && B::Rules.back().comment == L"组合规则" &&
            B::CommunityRemoved.size() == 1, "recovery lost rule fields");
    }
}

int main()
{
    try {
        const auto path = B::RulesPath();
        const auto backup = path + L".bak";
        Require(GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES, "use a clean test directory");
        Require(B::kFullscreenPollIntervalMs == 250, "fullscreen polling");
        Require(AppUpdate::Retryable(ERROR_WINHTTP_CONNECTION_ERROR) &&
            AppUpdate::Retryable(ERROR_WINHTTP_TIMEOUT) &&
            !AppUpdate::Retryable(ERROR_WINHTTP_SECURE_FAILURE) &&
            !AppUpdate::Retryable(ERROR_WINHTTP_SECURE_INVALID_CA), "network retry policy");
        Require(!WindowPicker::detail::IsPickerTarget(nullptr, POINT{}), "invalid picker target");
        Require(GetFileAttributesW(SampleLabels::LabelsPath().c_str()) == INVALID_FILE_ATTRIBUTES,
            "test requires empty labels");
        std::map<std::wstring, SampleLabels::Sample> labels;
        std::wstring line = L"2026-12-01 12:34:00 action=block | reason=heuristic(52) | title=测试 | class=Ad | exe=test.exe";
        for (auto label : { L"popup", L"notpopup" }) {
            auto sample = SampleLabels::ParseLine(line);
            sample.label = label;
            labels[line] = sample;
            Require(SampleLabels::Save(labels), "save label");
            SampleLabels::Load(labels);
            Require(labels.size() == 1 && labels.at(line).label == label &&
                labels.at(line).exe == L"test.exe" && labels.at(line).score == 52, "label roundtrip");
        }
        Require(B::ReloadRules() && B::Rules.size() == 4, "first run defaults");

        const std::string rules = R"({"rules":[{"list":"W","field":"exe","mode":"exact","pattern":"allow.exe"},
            {"list":"B","enabled":false,"comment":"组合规则","conditions":[{"field":"title","pattern":"popup"},{"field":"class","pattern":"test"}]}],
            "communityRemoved":["removed"]})";
        const std::string intentionallyEmpty = R"({"rules":[],"communityRemoved":["removed"]})";
        Put(backup, rules);
        Put(path, intentionallyEmpty);
        Require(B::ReloadRules() && B::Rules.empty() && Read(path) == intentionallyEmpty,
            "empty rules must not revive backup");

        Put(path, "");
        Require(B::ReloadRules(), "recover zero-byte file");
        CheckRecovery(path, rules);
        Require(DeleteFileW(path.c_str()), "remove primary for missing file test");
        Require(B::ReloadRules(), "recover missing file");
        CheckRecovery(path, rules);

        const std::string bad = R"({"rules":[{"field":"exe","pattern":"allow.exe"},{"field":"unknown","pattern":"bad"}]})";
        Put(path, bad);
        if (!B::ReloadRules())
            throw std::runtime_error("recover malformed file: " + B::WStringToUtf8(B::RuleLoadError()));
        CheckRecovery(path, rules);
        WIN32_FIND_DATAW data{};
        auto search = FindFirstFileW((path + L".corrupt-*").c_str(), &data);
        Require(search != INVALID_HANDLE_VALUE, "original malformed file not preserved");
        bool foundOriginal = false;
        do {
            auto sibling = path.substr(0, path.find_last_of(L'\\') + 1) + data.cFileName;
            foundOriginal |= Read(sibling) == bad;
        } while (FindNextFileW(search, &data));
        FindClose(search);
        Require(foundOriginal, "original malformed bytes lost");

        auto lock = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Require(lock != INVALID_HANDLE_VALUE, "lock fixture");
        Require(!B::ReloadRules() && !B::RuleLoadError().empty(), "read failure should be visible");
        Require(!B::AddWhitelistExe(L"blocked.example") && B::Rules.size() == 2, "rule edit should be suspended");
        std::wstring message;
        Require(!B::MergeCommunityRules(rules, message), "community merge should be suspended");
        CloseHandle(lock);
        CheckRecovery(path, rules);
        Require(B::ReloadRules() && B::AddWhitelistExe(L"new.exe"), "retry should resume saves");

        const auto written = B::ReadRuleFile(path);
        Require(written.status == B::RuleFileStatus::Valid && written.rules.size() == 3 &&
            written.rules[1].comment == L"组合规则" && !written.rules[1].enabled,
            "saving and loading a rule must preserve its comment and enabled state");
        auto changedComment = written.rules[1];
        changedComment.comment = L"另一条注释";
        Require(B::RuleKey(changedComment) == B::RuleKey(written.rules[1]), "comment changed the rule key");

        Put(backup, bad);
        Put(path, " ");
        Require(!B::AddWhitelistExe(L"should-not-save.exe") && Read(path) == " " && Read(backup) == bad &&
            B::Rules.size() == 3, "broken files must not be replaced by an automatic write");
        std::cout << "Rule preservation and recovery tests passed\n";
        return 0;
    }
    catch (std::exception const& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
