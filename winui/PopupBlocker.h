#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <functional>
#include <algorithm>
#include <queue>
#include <map>
#include <unordered_map>
#include <memory>
#include <utility>
#ifdef POPKILLER_WIN7
#include "EmbeddedHeuristicML.h"
#else
#include "HeuristicML.h"
#endif
#include "AppSettings.h"
#include "HeuristicScorer.h"
#include "RuleTypes.h"
#include "RuleStorage.h"
#include "DailyLogs.h"
#include "WindowText.h"
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#ifndef POPKILLER_WIN7
#include <winrt/Windows.Web.Http.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Security.Cryptography.Core.h>
#include <winrt/Windows.Storage.Streams.h>
#endif
#include <cstdio>
#include <cwchar>
#include <ctime>

namespace PopupBlocker
{
    // ===== 常量 =====
    inline constexpr int kFieldCount = 4;                        // RuleIndex 字段数（exe/path/title/class）
    inline constexpr int kFlagWhite = 1;                         // 白名单位
    inline constexpr int kFlagBlack = 2;                         // 黑名单位
    inline constexpr int kFlagBoth = kFlagWhite | kFlagBlack;    // 白+黑
    inline constexpr long long kLogMaxBytes = 1024 * 1024;       // 日志文件大小上限
    inline constexpr size_t kUtf8BomLen = 3;                     // UTF-8 BOM 字节数
    inline constexpr size_t kWildcardMaxLen = 128;               // 通配符模式最大长度
    inline constexpr size_t kWildcardMaxStars = 16;              // 通配符 * 数量上限
    inline constexpr size_t kSha256HexLen = 64;                  // SHA256 十六进制串长度
    inline constexpr UINT kFullscreenPollIntervalMs = 250;       // 全屏状态轮询间隔（游戏模式下的响应上限）
    inline constexpr DWORD kReadyWaitMs = 2000;                  // 等待工作线程就绪超时
    inline constexpr int kMsPerMinute = 60000;                   // 每分钟毫秒数
    inline constexpr unsigned long long kNewlyCreatedWindowMs = 5000;   // 新创建进程判定窗口
    inline constexpr unsigned long long kFiletimeTicksPerMs = 10000ULL; // FILETIME 每毫秒 tick 数
    inline constexpr int kClassNameFallbackBuf = 256;            // 类名兜底缓冲长度
    inline constexpr int kTimestampBufferLen = 32;               // 日志时间戳缓冲长度
    inline constexpr int kHeuristicThresholdDefault = 70;        // 启发式阈值默认值
    inline constexpr int kHeuristicThresholdMin = 0;             // 启发式阈值下限
    inline constexpr int kHeuristicThresholdMax = 100;           // 启发式阈值上限

    inline std::vector<Rule> Rules;
    inline std::vector<std::wstring> CommunityRemoved;
    inline std::function<void(bool, std::wstring)> CommunityRulesFetchCallback;
    // 模型更新：state 0=已最新 1=有更新 -1=检查失败
    inline std::function<void(int, std::wstring, std::wstring, std::wstring)> ModelUpdateCheckCallback;
    inline std::function<void(bool, std::wstring)> ModelUpdateApplyCallback;
    inline std::mutex RulesMutex;

    inline std::mutex CallbackMutex;

    template <typename Sig, typename... Args>
    inline void SafeInvoke(std::function<Sig>& slot, Args&&... args)
    {
        std::function<Sig> f;
        { std::lock_guard lock(CallbackMutex); f = slot; }
        if (f) f(std::forward<Args>(args)...);
    }

    struct AcAutomaton
    {
        struct Node { std::map<wchar_t, int> next; int fail = 0; int out = 0; };
        std::vector<Node> nodes{ Node{} };

        void Add(std::wstring const& p, int flags)   // flags: 1=白 2=黑
        {
            int cur = 0;
            for (wchar_t c : p) {
                auto it = nodes[cur].next.find(c);
                if (it == nodes[cur].next.end()) {
                    // 先扩容再插入：emplace_back 会移动 Node（含 map），
                    // 先取到的迭代器随后失效（Debug 断言 _Mycont 为空）。
                    const int next = static_cast<int>(nodes.size());
                    nodes.emplace_back();
                    nodes[cur].next.emplace(c, next);
                    cur = next;
                }
                else {
                    cur = it->second;
                }
            }
            nodes[cur].out |= flags;
        }

        void Build()
        {
            std::queue<int> q;
            for (auto& kv : nodes[0].next) { nodes[kv.second].fail = 0; q.push(kv.second); }
            while (!q.empty()) {
                int u = q.front(); q.pop();
                nodes[u].out |= nodes[nodes[u].fail].out;   // 合并 fail 链输出
                for (auto& kv : nodes[u].next) {
                    int v = kv.second;
                    int f = nodes[u].fail;
                    while (f && !nodes[f].next.count(kv.first)) f = nodes[f].fail;
                    auto it = nodes[f].next.find(kv.first);
                    nodes[v].fail = (it != nodes[f].next.end() && it->second != v) ? it->second : 0;
                    q.push(v);
                }
            }
        }

        int Scan(std::wstring const& s) const
        {
            int flags = 0, cur = 0;
            for (wchar_t c : s) {
                while (cur && !nodes[cur].next.count(c)) cur = nodes[cur].fail;
                auto it = nodes[cur].next.find(c);
                cur = (it != nodes[cur].next.end()) ? it->second : 0;
                if (nodes[cur].out) {
                    flags |= nodes[cur].out;
                    if (flags == kFlagBoth) return flags;
                }
            }
            return flags;
        }
    };

    struct RuleIndex
    {
        std::unordered_map<std::wstring, int> exact[kFieldCount];
        AcAutomaton contains[kFieldCount];
        std::vector<Rule> wilds;        // 单条件通配符规则保留遍历
        std::vector<Rule> linear;       // 多条件 / 类名随机规则：事件时线性 AND 扫描
        bool hasExact[kFieldCount]{};
        bool hasContains[kFieldCount]{};
        bool hasWild[kFieldCount]{};
        bool hasLinear = false;
        bool empty = true;
    };

    inline std::shared_ptr<const RuleIndex> BuildRuleIndex(std::vector<Rule> const& rules)
    {
        auto idx = std::make_shared<RuleIndex>();
        for (auto const& r : rules) {
            if (!r.enabled) continue;           // 停用规则不进索引
            if (r.conditions.empty()) continue;
            idx->empty = false;

            // 仅「单条件且非类名随机」可进快速索引；其余走线性 AND
            if (r.conditions.size() != 1 || r.conditions[0].mode == MatchMode::RandomClass) {
                idx->linear.push_back(r);
                idx->hasLinear = true;
                continue;
            }

            RuleCondition const& c = r.conditions[0];
            int f = static_cast<int>(c.field);
            int flags = r.isWhitelist ? kFlagWhite : kFlagBlack;
            switch (c.mode) {
            case MatchMode::Exact:
                idx->exact[f][c.pattern] |= flags;
                idx->hasExact[f] = true;
                break;
            case MatchMode::Contains:
                idx->contains[f].Add(c.pattern, flags);
                idx->hasContains[f] = true;
                break;
            default:
                idx->wilds.push_back(r);
                idx->hasWild[f] = true;
                break;
            }
        }
        for (int f = 0; f < kFieldCount; ++f) if (idx->hasContains[f]) idx->contains[f].Build();
        return idx;
    }

    inline std::shared_ptr<const RuleIndex> RulesIndexView;

    inline std::atomic<bool> Running{ false };
    inline std::function<void()> EnabledChangedCallback;
    inline std::atomic<bool> ForceBlock{ false };
    inline std::atomic<bool> GameMode{ false };   // 游戏模式：全屏游戏时拦截焦点窃取
    inline std::wstring SelfExeName;
    inline std::atomic<bool> ToastNotify{ true };

    inline constexpr int kMLArbitrationLow = 35;
    inline constexpr int kMLArbitrationHigh = 95;

    inline std::atomic<bool> Paused{ false };
    inline std::atomic<bool> ShuttingDown{ false };
    inline std::atomic<bool> FullscreenGame{ false };   // 是否处于全屏游戏/全屏应用（轮询缓存）
    inline std::atomic<long long> PauseDeadlineMs{ 0 };
    inline std::atomic<int> PauseGen{ 0 };

    inline std::atomic<int> HeuristicMode{ 0 };
    inline std::atomic<int> HeuristicThreshold{ kHeuristicThresholdDefault };
    inline std::atomic<bool> VerboseLog{ false };
    inline std::atomic<bool> MLHeuristic{ false };
    inline std::atomic<bool> LogContent{ false };   // 把弹窗正文写进日志（默认关，读取带超时）

    enum class BlockEffect { Closed, Hidden };
    inline std::function<void(std::wstring const&, std::wstring const&, int, BlockEffect)> BlockOccurredCallback;

    inline long long NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // 是否处于全屏游戏/全屏应用：只读由工作线程定时刷新的缓存。
    // 钩子为 WINEVENT_OUTOFCONTEXT，回调送达时前台已切到弹窗，现场查询会读到弹窗状态，
    // 因此必须用“弹窗前”轮询到的缓存值判定。
    inline bool InFullscreenGame()
    {
        return FullscreenGame.load();
    }

    inline std::wstring LogPath(DailyLogs::Day day = DailyLogs::Today())
    {
        return DailyLogs::Path(day, false);
    }

    // 日志内存缓冲：按行累积，达阈值或显式 Flush 才落盘，减少高频拦截时的磁盘抖动。
    // 落盘由独立写线程完成，钩子线程只入缓冲并唤醒，避免前台被磁盘 IO 阻塞。
    inline std::mutex LogMutex;
    inline std::string LogBuffer;
    inline DailyLogs::Day LogBufferDay{}; // 由 LogMutex 保护。
    inline constexpr size_t kLogFlushBytes = 64 * 1024;      // 64KB
    inline constexpr size_t kLogBufferMax  = 8 * 1024 * 1024; // 8MB：写线程卡住时丢弃，防 OOM

    inline std::thread LogWriterThread;
    inline std::condition_variable LogCv;
    inline std::atomic<bool> LogQuit{ false };
    inline bool LogFlushRequested = false;   // 仅在 LogMutex 内访问
    inline bool LogWriting = false;          // 仅在 LogMutex 内访问
    inline std::atomic<bool> LogWriterRunning{ false };

    // 拿文件锁后再次检查日期，以免在维护线程清理后重建昨天的日志。
    inline void WriteLogBytes(DailyLogs::Day day, std::string const& bytes)
    {
        if (bytes.empty()) return;
        std::lock_guard files(DailyLogs::FileMutex);
        if (day != DailyLogs::Today() || !DailyLogs::EnsureDirectory(DailyLogs::Directory())) return;
        std::wstring p = LogPath(day);
        constexpr long long Limit = kLogMaxBytes;

        HANDLE handle = ::CreateFileW(p.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
            nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return;
        UserData::Handle file(handle);
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(handle, &info) || info.nNumberOfLinks != 1 ||
            !DailyLogs::IsRegularFile(info.dwFileAttributes)) return;
        auto size = (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        bool fresh = size == 0 || size > static_cast<unsigned long long>(Limit);
        LARGE_INTEGER offset{};
        if (!::SetFilePointerEx(handle, offset, nullptr, fresh ? FILE_BEGIN : FILE_END)) return;
        DWORD written{};
        if (fresh && (!::SetEndOfFile(handle) ||
            !::WriteFile(handle, DailyLogs::Utf8Bom, kUtf8BomLen, &written, nullptr))) return;
        ::WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        // 写失败：内容已由调用方从 LogBuffer 移出，直接丢弃，避免在写线程内无限重试。
    }

    // 写线程主循环：等待缓冲达阈值或显式 Flush 请求，取走缓冲后无锁落盘。
    inline void LogWriterMain()
    {
        for (;;)
        {
            std::string out;
            DailyLogs::Day day{};
            {
                std::unique_lock<std::mutex> lk(LogMutex);
                LogCv.wait(lk, [] { return LogQuit || LogFlushRequested || LogBuffer.size() >= kLogFlushBytes; });
                if (LogBuffer.empty() && LogQuit) return;
                out.swap(LogBuffer);
                day = LogBufferDay;
                LogFlushRequested = false;
                LogWriting = true;
            }
            WriteLogBytes(day, out);
            {
                std::lock_guard<std::mutex> lk(LogMutex);
                LogWriting = false;
            }
            LogCv.notify_all();
        }
    }

    inline void StartLogWriter()
    {
        if (LogWriterRunning.load()) return;
        LogQuit.store(false);
        LogWriterRunning.store(true);
        LogWriterThread = std::thread(LogWriterMain);
    }

    inline void StopLogWriter()
    {
        if (!LogWriterRunning.load()) return;
        { std::lock_guard<std::mutex> lk(LogMutex); LogQuit.store(true); }
        LogCv.notify_all();
        if (LogWriterThread.joinable()) LogWriterThread.join();
        LogWriterRunning.store(false);
    }

    // 供 UI/退出路径调用：请求写线程排空并等待落盘；写线程未运行时内联落盘。
    inline void FlushLog()
    {
        if (!LogWriterRunning)
        {
            std::lock_guard<std::mutex> lk(LogMutex);
            if (!LogBuffer.empty()) { std::string out; out.swap(LogBuffer); WriteLogBytes(LogBufferDay, out); }
            return;
        }
        { std::lock_guard<std::mutex> lk(LogMutex); LogFlushRequested = true; }
        LogCv.notify_all();
        std::unique_lock<std::mutex> lk(LogMutex);
        LogCv.wait(lk, [] { return LogBuffer.empty() && !LogFlushRequested && !LogWriting; });
    }

    // 非阻塞：只请求写线程尽快落盘，调用方不等待（供日志页定时器等 UI 路径使用）。
    inline void RequestFlushLog()
    {
        if (!LogWriterRunning) { FlushLog(); return; }
        { std::lock_guard<std::mutex> lk(LogMutex); LogFlushRequested = true; }
        LogCv.notify_all();
    }

    // 在途写入结束后，在日志锁内丢弃缓冲并清空当天文件。
    inline void ClearLog(DailyLogs::Day day = DailyLogs::Today())
    {
        std::unique_lock<std::mutex> lk(LogMutex);
        LogCv.wait(lk, [] { return !LogWriting; });
        std::lock_guard files(DailyLogs::FileMutex);
        if (day != DailyLogs::Today()) return;
        if (LogBufferDay == day) LogBuffer.clear();
        if (!DailyLogs::EnsureDirectory(DailyLogs::Directory())) return;

        auto path = LogPath(day);
        if (!DailyLogs::IsRegularFile(::GetFileAttributesW(path.c_str()))) return;
        FILE* f{};
        if (_wfopen_s(&f, path.c_str(), L"wb") == 0 && f) ::fclose(f);
    }

    inline bool WildcardMatch(const wchar_t* str, const wchar_t* pat) {
        // pattern 来自远端，病态 * 密集会反复回溯：过长或 * 过多时退化为精确比较，避免高开销重复求值
        size_t patLen = 0, starCount = 0;
        for (const wchar_t* q = pat; *q; ++q) { ++patLen; if (*q == L'*') ++starCount; }
        if (patLen > kWildcardMaxLen || starCount > kWildcardMaxStars) return ::wcscmp(str, pat) == 0;

        const wchar_t* s = str, * p = pat;
        const wchar_t* star_s = nullptr, * star_p = nullptr;
        while (*s) {
            if (*p == L'?' || ::towlower(*p) == ::towlower(*s)) { s++; p++; }
            else if (*p == L'*') { star_p = p++; star_s = s; }
            else if (star_p) { p = star_p + 1; s = ++star_s; }
            else return false;
        }
        while (*p == L'*') p++;
        return *p == L'\0';
    }

    inline void InitSelfExeName()
    {
        std::wstring p = GetSelfPath();
        auto pos = p.find_last_of(L"\\/");
        SelfExeName = Lower((pos == std::wstring::npos) ? p : p.substr(pos + 1));
    }

    inline bool LooksLikePopup(HWND hwnd)
    {
        LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
        LONG ex = ::GetWindowLongW(hwnd, GWL_EXSTYLE);

        if (::GetWindow(hwnd, GW_OWNER)) return true;
        if (ex & WS_EX_TOOLWINDOW) return true;

        bool resizable = (style & WS_THICKFRAME) != 0;
        bool hasMinMax = (style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) != 0;
        if (!resizable && !hasMinMax) return true;

        return false;
    }

    // 由 RulesMutex 保护，失败时保留内存中的最后一次有效快照。
    inline bool RulesLoaded{};
    inline std::wstring RulesLoadError;

    inline std::wstring RuleLoadError()
    {
        std::lock_guard lock(RulesMutex);
        return RulesLoadError;
    }

    inline bool ReloadRules()
    {
        std::lock_guard lock(RulesMutex);
        std::vector<Rule> rules;
        std::vector<std::wstring> removed;
        RulesLoadError = LoadRulesJson(RulesPath(), rules, removed, !RulesLoaded);
        if (!RulesLoadError.empty()) return false;

        auto index = BuildRuleIndex(rules);
        Rules = std::move(rules);
        CommunityRemoved = std::move(removed);
        RulesIndexView = std::move(index);
        RulesLoaded = true;
        return true;
    }

    // 唯一允许改 Rules / CommunityRemoved 的入口：持锁内读-改-写 + 重建索引 + 落盘，
    // 保证 Rules 与 RulesIndexView 原子一致，避免各处锁外「读-改-写」互相覆盖。
    inline bool MutateRules(std::function<void(std::vector<Rule>&, std::vector<std::wstring>&)> mutate)
    {
        std::lock_guard<std::mutex> lock(RulesMutex);
        if (!RulesLoaded || !RulesLoadError.empty()) return false;
        std::vector<Rule> rules;
        std::vector<std::wstring> removed;
        RulesLoadError = LoadRulesJson(RulesPath(), rules, removed, false);
        if (!RulesLoadError.empty()) return false;
        mutate(rules, removed);
        auto index = BuildRuleIndex(rules);
        if (!SaveRulesJson(rules, removed)) return false;
        Rules = std::move(rules);
        CommunityRemoved = std::move(removed);
        RulesIndexView = std::move(index);
        return true;
    }

    inline void SaveRules(std::vector<Rule> const& newRules)
    {
        MutateRules([&](std::vector<Rule>& rules, std::vector<std::wstring>&) { rules = newRules; });
    }

    inline bool ImportLocalRules(std::vector<Rule> const& incoming, size_t& added)
    {
        size_t count = 0;
        if (!MutateRules([&](std::vector<Rule>& rules, std::vector<std::wstring>&) {
            for (auto rule : incoming)
            {
                auto key = RuleKey(rule);
                if (std::any_of(rules.begin(), rules.end(),
                    [&](auto const& existing) { return RuleKey(existing) == key; })) continue;
                rule.fromCommunity = false;
                rules.push_back(std::move(rule));
                ++count;
            }
        })) return false;
        added = count;
        return true;
    }

    inline bool AddWhitelistExe(std::wstring const& exe)
    {
        Rule r;
        r.isWhitelist = true;
        RuleCondition c;
        c.field = RuleField::Exe;
        c.mode = MatchMode::Exact;
        c.pattern = Lower(exe);
        r.conditions.push_back(std::move(c));

        std::wstring k = RuleKey(r);
        bool added = false;
        bool saved = MutateRules([&](std::vector<Rule>& rules, std::vector<std::wstring>&) {
            bool exists = std::any_of(rules.begin(), rules.end(),
                [&](Rule const& e) { return RuleKey(e) == k; });
            if (!exists) { rules.push_back(r); added = true; }
        });
        return saved && added;
    }

    inline void ReadPreferences()
    {
        ForceBlock = AppSettings::ReadInt(L"Blocker", L"ForceBlock", 0) == 1;
        HeuristicMode = AppSettings::ReadInt(L"Blocker", L"HeuristicMode", 0);
        HeuristicThreshold = std::clamp(AppSettings::ReadInt(L"Blocker", L"HeuristicThreshold", kHeuristicThresholdDefault), kHeuristicThresholdMin, kHeuristicThresholdMax);
        VerboseLog = AppSettings::ReadInt(L"Blocker", L"VerboseLog", 0) == 1;
        MLHeuristic = AppSettings::ReadInt(L"Blocker", L"MLHeuristic", 0) == 1;
        ToastNotify = AppSettings::ReadInt(L"Blocker", L"ToastNotify", 1) == 1;
        LogContent = AppSettings::ReadInt(L"Blocker", L"LogContent", 0) == 1;
        GameMode = AppSettings::ReadInt(L"Blocker", L"GameMode", 0) == 1;
    }

    inline void SyncFromSettings()
    {
        ReadPreferences();
        ReloadRules();
    }

    inline std::wstring ParseExpectedSha(std::string const& text)
    {
        std::wstring w = Utf8ToWString(text);
        auto pos = w.find(L':');
        std::wstring hex = (pos != std::wstring::npos) ? w.substr(pos + 1) : w;
        size_t b = hex.find_first_not_of(L" \t\r\n");
        size_t e = hex.find_last_not_of(L" \t\r\n");
        if (b == std::wstring::npos) return {};
        return Lower(hex.substr(b, e - b + 1));
    }

    // 社区规则拉取节流：成功后 12 小时内不重复拉取（失败不记时间，下次进页面或点「重试」立即重试）。
    // 记录写在 ini 里，重启后仍有效，避免每次进入拦截页都打两枪 GitHub。
    inline constexpr int kCommunityRulesOkTtlMin = 12 * 60;

    inline long long WallClockMinutes()
    {
        return static_cast<long long>(std::time(nullptr) / 60);
    }

    inline std::atomic<bool> CommunityFetching{ false };   // 已有一次拉取在跑（防重复请求）

    inline bool ShouldFetchCommunityRules()
    {
        long long t = AppSettings::ReadInt(L"Blocker", L"CommunityRulesFetchedAt", 0);
        if (t <= 0) return true;            // 从未成功拉取过
        long long now = WallClockMinutes();
        if (now < t) return true;           // 系统时间被回拨：按过期处理
        return now - t >= kCommunityRulesOkTtlMin;
    }

    // 不拉取时页面显示的状态文案
    inline std::wstring CommunityRulesStatusText()
    {
        long long t = AppSettings::ReadInt(L"Blocker", L"CommunityRulesFetchedAt", 0);
        long long now = WallClockMinutes();
        long long mins = (t > 0 && now >= t) ? (now - t) : 0;
        if (mins < 60) return L"社区规则已启用（刚刚检查过更新）";
        return L"社区规则已启用（" + std::to_wstring(mins / 60) + L" 小时前检查过更新）";
    }

    inline constexpr wchar_t kCommunityHost[] = L"raw.githubusercontent.com";
    inline constexpr wchar_t kCommunityPath[] = L"/lmg325586/PopKiller/master/";

    // 网络层校验原始响应的 SHA-256 后，统一在锁内合并规则和墓碑。
    inline bool MergeCommunityRules(std::string const& body, std::wstring& message)
    {
        message = RuleLoadError();
        if (!message.empty()) return false;
        std::vector<Rule> fetched;
        if (!ParseRulesFromJsonString(body, fetched)) {
            message = L"JSON 解析失败";
            return false;
        }

        size_t added = 0;
        if (AppSettings::ReadInt(L"Blocker", L"CommunityRulesEnabled", 1) == 1) {
            bool saved = MutateRules([&](std::vector<Rule>& rules, std::vector<std::wstring>& removed) {
                for (auto& rule : fetched) {
                    std::wstring key = RuleKey(rule);
                    if (std::find(removed.begin(), removed.end(), key) != removed.end()) continue;
                    if (std::any_of(rules.begin(), rules.end(),
                        [&](Rule const& existing) { return RuleKey(existing) == key; })) continue;

                    rule.fromCommunity = true;
                    rules.push_back(std::move(rule));
                    ++added;
                }
            });
            if (!saved) {
                message = RuleLoadError();
                if (message.empty()) message = L"无法保存 rules.json";
                return false;
            }
        }
        AppSettings::WriteInt(L"Blocker", L"CommunityRulesFetchedAt", static_cast<int>(WallClockMinutes()));
        message = std::to_wstring(added);
        return true;
    }

#ifndef POPKILLER_WIN7
    inline std::wstring Sha256Hex(winrt::Windows::Storage::Streams::IBuffer const& buf)
    {
        using namespace winrt::Windows::Security::Cryptography;
        using namespace winrt::Windows::Security::Cryptography::Core;
        auto provider = HashAlgorithmProvider::OpenAlgorithm(HashAlgorithmNames::Sha256());
        auto hashed = provider.HashData(buf);
        return Lower(std::wstring(CryptographicBuffer::EncodeToHexString(hashed)));
    }

    inline winrt::Windows::Foundation::IAsyncAction FetchCommunityRulesAsync()
    {
        using namespace winrt::Windows::Web::Http;
        if (auto error = RuleLoadError(); !error.empty()) {
            SafeInvoke(CommunityRulesFetchCallback, false, error);
            co_return;
        }
        if (CommunityFetching.exchange(true)) co_return;   // 已有请求在跑，直接复用那一次
        struct FetchGuard { ~FetchGuard() { CommunityFetching.store(false); } } guard;
        bool ok = false;
        std::wstring msg;
        std::string body;
        bool verified = false;
        try {
            HttpClient client;
            std::wstring base = std::wstring(L"https://") + kCommunityHost + kCommunityPath;
            std::wstring tick = L"?t=" + std::to_wstring(::GetTickCount64());

            HttpResponseMessage shaResp = co_await client.GetAsync(
                winrt::Windows::Foundation::Uri(base + L"community_rules_sha256" + tick));
            if (shaResp.StatusCode() == winrt::Windows::Web::Http::HttpStatusCode::Ok) {
                std::string shaText = winrt::to_string(co_await shaResp.Content().ReadAsStringAsync());
                std::wstring expected = ParseExpectedSha(shaText);
                if (expected.size() == kSha256HexLen) {
                    HttpResponseMessage resp = co_await client.GetAsync(
                        winrt::Windows::Foundation::Uri(base + L"community_rules.json" + tick));
                    if (resp.StatusCode() == winrt::Windows::Web::Http::HttpStatusCode::Ok) {
                        auto buf = co_await resp.Content().ReadAsBufferAsync();
                        body.assign(reinterpret_cast<char const*>(buf.data()), buf.Length());
                        if (Sha256Hex(buf) == expected) verified = true;
                        else msg = L"SHA256 校验失败";
                    }
                    else msg = L"HTTP " + std::to_wstring(static_cast<int>(resp.StatusCode()));
                }
                else msg = L"校验文件格式错误";
            }
            else msg = L"校验文件 HTTP " + std::to_wstring(static_cast<int>(shaResp.StatusCode()));

            if (verified) ok = MergeCommunityRules(body, msg);
        }
        catch (...) {
            msg = L"网络错误";
        }

        if (ShuttingDown.load()) co_return;

        SafeInvoke(CommunityRulesFetchCallback, ok, msg);
    }

    // ===== ML 模型在线更新（复用社区规则的 GitHub raw 拉取/校验方式）=====

    // 模型在线更新的写入位置：受保护安装写程序目录会失败，统一写数据目录（加载时优先读它）
    inline std::wstring ModelDir()
    {
        auto dir = UserData::ModelDirectory();
        return dir.empty() ? std::wstring{} : dir + L"\\";
    }

    // "YY.MM.N" → (yy,mm,n)
    inline bool ParseModelVersion(std::wstring const& s, int& yy, int& mm, int& n)
    {
        int a[3] = { 0, 0, 0 }; int idx = 0;
        for (wchar_t c : s) {
            if (c == L'.') { if (++idx > 2) return false; continue; }
            if (c < L'0' || c > L'9') return false;
            a[idx] = a[idx] * 10 + (c - L'0');
        }
        if (idx != 2) return false;
        yy = a[0]; mm = a[1]; n = a[2];
        return true;
    }

    inline bool ModelVersionGreater(std::wstring const& remote, std::wstring const& local)
    {
        int ry, rm, rn, ly, lm, ln;
        if (!ParseModelVersion(remote, ry, rm, rn) || !ParseModelVersion(local, ly, lm, ln)) return false;
        if (ry != ly) return ry > ly;
        if (rm != lm) return rm > lm;
        return rn > ln;
    }

    // 抓远端 StaticML/popup_models.json，与本地版本比较；有更新/失败均通过回调通知（离线静默）。
    inline winrt::Windows::Foundation::IAsyncAction FetchModelUpdateCheckAsync()
    {
        using namespace winrt::Windows::Web::Http;
        int state = -1;
        std::wstring remote, local, msg;
        try {
            local = HeuristicML::StaticModelVersion();
            HttpClient client;
            std::wstring tick = L"?t=" + std::to_wstring(::GetTickCount64());
            HttpResponseMessage resp = co_await client.GetAsync(winrt::Windows::Foundation::Uri(
                L"https://raw.githubusercontent.com/lmg325586/PopKiller/master/StaticML/popup_models.json" + tick));
            if (resp.StatusCode() == HttpStatusCode::Ok) {
                std::string body = winrt::to_string(co_await resp.Content().ReadAsStringAsync());
                auto j = nlohmann::json::parse(body, nullptr, false);
                if (!j.is_discarded() && j.contains("version")) {
                    remote = Utf8ToWString(j.value("version", ""));
                    if (!remote.empty())
                        state = (local.empty() || ModelVersionGreater(remote, local)) ? 1 : 0;
                    else msg = L"清单缺少版本号";
                }
                else msg = L"清单解析失败";
            }
            else msg = L"HTTP " + std::to_wstring(static_cast<int>(resp.StatusCode()));
        }
        catch (...) { msg = L"网络错误"; }

        if (ShuttingDown.load()) co_return;
        SafeInvoke(ModelUpdateCheckCallback, state, remote, local, msg);
    }

    // 下载 popup_rf/lr.onnx + 清单，按清单内 sha256 校验后写入数据目录 StaticML\ 并重载 ML。
    inline winrt::Windows::Foundation::IAsyncAction ApplyModelUpdateAsync()
    {
        using namespace winrt::Windows::Web::Http;
        bool ok = false;
        std::wstring msg;
        try {
            HttpClient client;
            std::wstring base = L"https://raw.githubusercontent.com/lmg325586/PopKiller/master/StaticML/";
            std::wstring tick = L"?t=" + std::to_wstring(::GetTickCount64());

            HttpResponseMessage mresp = co_await client.GetAsync(
                winrt::Windows::Foundation::Uri(base + L"popup_models.json" + tick));
            if (mresp.StatusCode() != HttpStatusCode::Ok) {
                msg = L"清单 HTTP " + std::to_wstring(static_cast<int>(mresp.StatusCode()));
            }
            else {
                auto mbuf = co_await mresp.Content().ReadAsBufferAsync();
                std::string mbody(reinterpret_cast<char const*>(mbuf.data()), mbuf.Length());
                auto j = nlohmann::json::parse(mbody, nullptr, false);
                if (j.is_discarded() || !j.contains("sha256")) {
                    msg = L"清单解析失败";
                }
                else {
                    std::wstring dir = ModelDir();
                    auto version = Utf8ToWString(j.value("version", ""));
                    auto current = HeuristicML::StaticModelVersion();
                    if (version.empty() || (!current.empty() && !ModelVersionGreater(version, current))) {
                        SafeInvoke(ModelUpdateApplyCallback, false, std::wstring(L"未发现更高版本的模型。"));
                        co_return;
                    }
                    std::vector<std::pair<std::wstring, std::string>> updates;
                    struct MF { const wchar_t* name; const char* key; };
                    const MF files[] = { { L"popup_rf.onnx", "rf" }, { L"popup_lr.onnx", "lr" } };
                    bool allOk = !dir.empty();
                    if (!allOk) msg = L"模型目录不可用";
                    for (auto const& f : files) {
                        if (!allOk) break;
                        std::string expect = j["sha256"].value(f.key, "");
                        HttpResponseMessage r = co_await client.GetAsync(
                            winrt::Windows::Foundation::Uri(base + f.name + tick));
                        if (r.StatusCode() != HttpStatusCode::Ok) {
                            msg = std::wstring(f.name) + L" HTTP"; allOk = false; break;
                        }
                        auto buf = co_await r.Content().ReadAsBufferAsync();
                        if (expect.size() != kSha256HexLen || Sha256Hex(buf) != Utf8ToWString(expect)) {
                            msg = std::wstring(f.name) + L" SHA256 校验失败"; allOk = false; break;
                        }
                        updates.emplace_back(dir + f.name, std::string(reinterpret_cast<char const*>(buf.data()), buf.Length()));
                    }
                    if (allOk) {
                        // 两个模型全部校验通过后再替换，清单最后发布。写入或加载失败则恢复旧文件。
                        updates.emplace_back(dir + L"popup_models.json", std::move(mbody));
                        std::vector<std::pair<bool, std::string>> originals;
                        for (auto const& entry : updates) {
                            std::string bytes;
                            DWORD error{};
                            bool exists = ReadFileToUtf8String(entry.first, bytes, FILE_SHARE_READ, &error);
                            if (!exists && error != ERROR_FILE_NOT_FOUND) { allOk = false; break; }
                            originals.emplace_back(exists, std::move(bytes));
                        }
                        size_t written = 0;
                        if (allOk) {
                            for (auto const& entry : updates) {
                                if (!WriteUtf8StringToFile(entry.first, entry.second)) break;
                                ++written;
                            }
                        }
                        auto& engine = HeuristicML::GetInstance();
                        if (written == updates.size()) {
                            engine.Reload();
                            ok = engine.Ready();
                        }
                        if (!ok) {
                            bool restored = true;
                            while (written) {
                                auto const& path = updates[--written].first;
                                auto const& old = originals[written];
                                if (old.first ? !WriteUtf8StringToFile(path, old.second) : !::DeleteFileW(path.c_str()))
                                    restored = false;
                            }
                            engine.Reload();
                            msg = restored ? L"模型更新失败，已保留原模型。" : L"模型还原失败，请检查数据目录。";
                        } else msg = version;
                    }
                }
            }
        }
        catch (...) { msg = L"网络错误"; }

        if (ShuttingDown.load()) co_return;
        SafeInvoke(ModelUpdateApplyCallback, ok, msg);
    }

#endif

    inline void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

    namespace detail
    {
        inline std::thread Worker;
        inline HWINEVENTHOOK HookShow{};
        inline HWINEVENTHOOK HookFg{};
        inline std::mutex WorkerMutex;   // 串行化 Start/Stop，避免 Running 与 Worker 状态错配
        inline HANDLE ReadyEvent{};      // 手动重置事件：本线程消息队列已建立
        inline std::atomic<DWORD> LastForegroundPid{ 0 };   // 上一个前台窗口的 pid（“同进程”特征用）

        inline std::wstring GetProcessName(HWND hwnd)
        {
            DWORD pid{};
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (!pid) return {};
            return HeuristicScorer::detail::GetProcInfo(pid).name;
        }

        inline std::wstring GetProcessPath(HWND hwnd)
        {
            DWORD pid{};
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (!pid) return {};
            return HeuristicScorer::detail::GetProcInfo(pid).path;
        }

        inline bool IsProtected(HWND hwnd)
        {
            std::wstring exe = GetProcessName(hwnd);
            if (!SelfExeName.empty() && exe == SelfExeName) return true;

            static const wchar_t* list[] = {
                // 外壳与桌面
                L"explorer.exe", L"dwm.exe", L"sihost.exe",
                L"shellexperiencehost.exe", L"startmenuexperiencehost.exe",
                L"searchui.exe", L"searchhost.exe", L"searchapp.exe",
                L"lockapp.exe", L"applicationframehost.exe", L"backgroundtaskhost.exe",
                L"runtimebroker.exe", L"credentialuibroker.exe", L"consent.exe",
                L"peopleexperiencehost.exe",
                // 登录与安全
                L"winlogon.exe", L"logonui.exe", L"smartscreen.exe", L"securityhealthsystray.exe",
                // 输入法与辅助功能
                L"ctfmon.exe", L"textinputhost.exe", L"tabtip.exe", L"osk.exe",
                L"narrator.exe", L"magnify.exe", L"sethc.exe", L"utilman.exe",
                // 系统工具与对话框
                L"taskmgr.exe", L"systemsettings.exe", L"systemsettingsbroker.exe",
                L"control.exe", L"mmc.exe", L"openwith.exe", L"msiexec.exe",
                L"sndvol.exe", L"snippingtool.exe", L"screensketch.exe",
                L"mstsc.exe", L"conhost.exe", L"shellhost.exe",
                L"mspaint.exe", L"calc.exe",L"svchost.exe", L"services.exe", L"lsass.exe", L"csrss.exe",
                // Win11 小组件
                L"widgets.exe", L"widgetservice.exe",
                // 常见软件
                L"msedge.exe",L"windowsterminal.exe",L"chrome.exe",L"firefox.exe",
            };
            for (auto p : list) if (exe == p) return true;
            return false;
        }

        inline std::wstring GetTitle(HWND hwnd)
        {
            int len = ::GetWindowTextLengthW(hwnd);
            if (len <= 0) return {};
            std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
            int written = ::GetWindowTextW(hwnd, buf.data(), len + 1);
            if (written <= 0) return {};
            buf.resize(static_cast<size_t>(written));
            return Lower(buf);
        }
        inline std::wstring GetClass(HWND hwnd)
        {
            int len = ::GetClassNameW(hwnd, nullptr, 0);   // 两遍法：先取所需长度
            if (len > 0) {
                std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
                int written = ::GetClassNameW(hwnd, buf.data(), len + 1);
                if (written > 0) { buf.resize(static_cast<size_t>(written)); return Lower(buf); }
            }
            WCHAR stack[kClassNameFallbackBuf]{};   // 兜底：长度查询失败时退回固定缓冲
            int written = ::GetClassNameW(hwnd, stack, kClassNameFallbackBuf);
            if (written <= 0) return {};
            return Lower(std::wstring(stack, static_cast<size_t>(written)));
        }

        // 单条件求值：target 为该条件字段的取值
        inline bool EvalCondition(RuleCondition const& c, std::wstring const& target)
        {
            switch (c.mode) {
            case MatchMode::RandomClass: return HeuristicScorer::LooksLikeRandomClass(target);
            case MatchMode::Exact:       return target == c.pattern;
            case MatchMode::Contains:    return target.find(c.pattern) != std::wstring::npos;
            case MatchMode::Wildcard:    return WildcardMatch(target.c_str(), c.pattern.c_str());
            }
            return false;
        }

        // 0=未命中, 1=白名单, 2=黑名单
        inline int Match(HWND hwnd) {
            std::shared_ptr<const RuleIndex> idx;
            { std::lock_guard lock(RulesMutex); idx = RulesIndexView; }
            if (!idx || idx->empty) return 0;

            std::wstring t[kFieldCount];
            bool loaded[kFieldCount]{};
            auto target = [&](int f) -> std::wstring const& {
                if (!loaded[f]) {
                    switch (f) {
                    case 0: t[f] = GetProcessName(hwnd); break;
                    case 1: t[f] = GetProcessPath(hwnd); break;
                    case 2: t[f] = GetTitle(hwnd); break;
                    default: t[f] = GetClass(hwnd); break;
                    }
                    loaded[f] = true;
                }
                return t[f];
                };

            int flags = 0;
            for (int f = 0; f < kFieldCount && flags != kFlagBoth; ++f) {
                if (!idx->hasExact[f] && !idx->hasContains[f] && !idx->hasWild[f]) continue; // 无规则 field：零系统调用
                if (idx->hasExact[f] || idx->hasContains[f]) {
                    std::wstring const& s = target(f);
                    if (idx->hasExact[f]) {
                        auto it = idx->exact[f].find(s);
                        if (it != idx->exact[f].end()) flags |= it->second;
                    }
                    if (idx->hasContains[f]) flags |= idx->contains[f].Scan(s);
                }
            }
            for (auto const& r : idx->wilds) {
                if (flags == kFlagBoth) break;
                RuleCondition const& c = r.conditions[0];
                if (WildcardMatch(target(static_cast<int>(c.field)).c_str(), c.pattern.c_str()))
                    flags |= r.isWhitelist ? kFlagWhite : kFlagBlack;
            }
            if (idx->hasLinear) {
                for (auto const& r : idx->linear) {
                    if (flags == kFlagBoth) break;
                    bool all = true;
                    for (auto const& c : r.conditions) {
                        if (!EvalCondition(c, target(static_cast<int>(c.field)))) { all = false; break; }
                    }
                    if (all) flags |= r.isWhitelist ? kFlagWhite : kFlagBlack;
                }
            }
            return (flags & kFlagWhite) ? kFlagWhite : (flags & kFlagBlack) ? kFlagBlack : 0;
        }

        inline void Log(std::wstring const& s)
        {
            try
            {
                SYSTEMTIME st{}; ::GetLocalTime(&st);
                WCHAR ts[kTimestampBufferLen]{};
                swprintf_s(ts, L"%04d-%02d-%02d %02d:%02d:%02d ",
                    st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
                std::wstring full = ts + s;

                int chars = static_cast<int>(full.size());
                int need = ::WideCharToMultiByte(CP_UTF8, 0, full.data(), chars, nullptr, 0, nullptr, nullptr);
                if (need <= 0) return;

                std::lock_guard<std::mutex> lock(LogMutex);
                auto day = DailyLogs::DateKey(st);
                if (day != DailyLogs::Today()) return;
                if (LogBufferDay != day)
                {
                    LogBuffer.clear();
                    LogBufferDay = day;
                }
                size_t add = static_cast<size_t>(need) + 2;   // 内容 + CRLF
                if (LogBuffer.size() + add > kLogBufferMax)       // 写线程卡住/资源紧张：丢弃本条，绝不 OOM
                    return;
                size_t old = LogBuffer.size();
                LogBuffer.resize(old + static_cast<size_t>(need));
                ::WideCharToMultiByte(CP_UTF8, 0, full.data(), chars, LogBuffer.data() + old, need, nullptr, nullptr);
                LogBuffer += "\r\n";
                if (LogBuffer.size() >= kLogFlushBytes)
                {
                    if (LogWriterRunning)
                    {
                        LogFlushRequested = true;
                        LogCv.notify_all();
                    }
                    else
                    {
                        // 写线程未运行（引擎未 Start）：内联落盘，保证不丢日志。
                        std::string out; out.swap(LogBuffer);
                        WriteLogBytes(LogBufferDay, out);
                    }
                }
            }
            catch (...) { /* 钩子线程绝不抛出：日志失败不影响拦截 */ }
        }

        struct EventVerdict {
            std::wstring action = L"monitor";
            std::wstring reason;
            std::wstring detail;
            bool shouldBlock = false;
            bool shouldLog = false;
            int  matchResult = 0;
        };

        inline bool PassEventFilter(HWND hwnd, LONG idObject, LONG idChild)
        {
            if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return false;
            if (!::IsWindowVisible(hwnd)) return false;
            if (::GetAncestor(hwnd, GA_ROOT) != hwnd) return false;
            if (IsProtected(hwnd)) return false;
            return true;
        }

        // 游戏覆盖层/OSD 进程：全屏游戏时它们新建的窗口不应算焦点窃取
        inline bool IsOverlayProcess(std::wstring const& exe)
        {
            // Xbox 游戏栏：gamebar.exe / gamebarftserver.exe 等
            if (exe.rfind(L"gamebar", 0) == 0) return true;
            // RivaTuner Statistics Server（MSI Afterburner OSD）
            if (exe == L"rtss.exe") return true;
            if (exe.rfind(L"rtsshooksloader", 0) == 0) return true;
            return false;
        }

        // 系统选择器宿主进程（文件/文件夹选择器等）：其窗口不是弹窗，直接跳过。
        // 进程名可伪造，只有进程可信（系统目录或签名）时才跳过。
        inline bool IsTrustedPickerHost(HWND hwnd)
        {
            if (GetProcessName(hwnd) != L"pickerhost.exe") return false;
            return HeuristicScorer::IsTrustedProcess(GetProcessPath(hwnd));
        }

        // 基础设施窗口（与启发式硬过滤同源）：类名命中、崩溃报告对话框、覆盖层进程或尺寸为 0 → 不当作弹窗/焦点窃取
        inline bool IsInfraWindow(HWND hwnd)
        {
            RECT r{};
            if (::GetWindowRect(hwnd, &r)) {
                if (r.right - r.left <= 0 || r.bottom - r.top <= 0) return true;
            }
            std::wstring cls = GetClass(hwnd);
            if (HeuristicScorer::IsInfraClass(cls)) {
                // 可伪造类（SysShadow / tooltips_class32 / dragvisualwindow）只对可信进程跳过
                if (!HeuristicScorer::IsSpoofableInfraClass(cls) ||
                    HeuristicScorer::IsTrustedProcess(GetProcessPath(hwnd)))
                    return true;
            }
            std::wstring exe = GetProcessName(hwnd);
            if (HeuristicScorer::IsCrashReporterDialog(cls, exe)) return true;
            return IsOverlayProcess(exe);
        }

        inline EventVerdict EvaluateWindow(HWND hwnd, DWORD idEventTime, DWORD prevForegroundPid)
        {
            EventVerdict v;
            int heuristicMode = HeuristicMode.load();
            bool isPopup = LooksLikePopup(hwnd);
            v.matchResult = Match(hwnd);

            if (v.matchResult == kFlagWhite) {
                v.reason = L"whitelist";
                v.action = L"allow";
            }
            else if (v.matchResult == kFlagBlack) {
                v.reason = L"blacklist";
                if (ForceBlock || isPopup) { v.shouldBlock = true; v.action = L"block"; }
            }
            else if (heuristicMode > 0) {

                HeuristicScorer::Features f = HeuristicScorer::ExtractFeatures(hwnd, idEventTime, prevForegroundPid);
                int score = HeuristicScorer::ScoreWindow(f, v.detail);

                v.detail += L" raw=" + HeuristicScorer::BuildRawBits(f);

                bool mlYes = false;
                bool useML = MLHeuristic.load();
                if (useML) {
                    if (score >= kMLArbitrationLow && score <= kMLArbitrationHigh) {
                        mlYes = HeuristicML::GetInstance().Predict(hwnd, idEventTime, prevForegroundPid);
                        v.detail += mlYes ? L" ml=Y" : L" ml=N";
                    }
                    else {
                        v.detail += L" ml=-";
                    }
                }
                v.reason = L"heuristic(" + std::to_wstring(score) + L")";
                if (heuristicMode == 2) {
                    bool block;
                    if (score > kMLArbitrationHigh) block = true;
                    else if (score < kMLArbitrationLow) block = false;
                    else block = useML ? mlYes : (score >= HeuristicThreshold);
                    if (block) { v.shouldBlock = true; v.action = L"block"; }
                }
            }
            else {
                v.reason = L"heuristic_off";
            }

            v.shouldLog = VerboseLog || v.shouldBlock || v.matchResult == kFlagWhite || v.matchResult == kFlagBlack;
            return v;
        }

        struct WindowSnapshot {
            HWND hwnd{};
            DWORD pid{}, tid{};
            std::wstring cls, title, exe;
        };

        inline WindowSnapshot CaptureWindow(HWND hwnd)
        {
            WindowSnapshot w{};
            w.hwnd = hwnd;
            w.tid = ::GetWindowThreadProcessId(hwnd, &w.pid);
            w.cls = GetClass(hwnd);
            w.title = GetTitle(hwnd);
            w.exe = GetProcessName(hwnd);
            return w;
        }

        inline bool SameWindow(WindowSnapshot const& w)
        {
            DWORD pid{};
            auto tid = ::GetWindowThreadProcessId(w.hwnd, &pid);
            return tid && tid == w.tid && pid == w.pid && !w.cls.empty() && GetClass(w.hwnd) == w.cls;
        }

        inline void WriteEventLog(WindowSnapshot const& w, DWORD idEvent, EventVerdict const& v)
        {
            std::wstring logMsg = L"action=" + v.action +
                L" | ev=" + (idEvent == EVENT_OBJECT_SHOW ? L"SHOW" : L"FG") +
                L" | reason=" + v.reason;
            if (!v.detail.empty()) logMsg += L" | " + v.detail;
            Log(logMsg + L" | title=" + w.title + L" | class=" + w.cls + L" | exe=" + w.exe);
        }

        // 目标窗口进程是否刚创建（默认 5 秒内）
        inline bool IsNewlyCreated(HWND hwnd, unsigned long long withinMs = kNewlyCreatedWindowMs)
        {
            DWORD pid = 0;
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (!pid) return false;
            unsigned long long cre = HeuristicScorer::detail::GetProcInfo(pid).createTime;
            if (!cre) return false;

            FILETIME nowFt{};
            ::GetSystemTimeAsFileTime(&nowFt);
            ULARGE_INTEGER now{};
            now.LowPart = nowFt.dwLowDateTime; now.HighPart = nowFt.dwHighDateTime;
            if (now.QuadPart <= cre) return false;
            return ((now.QuadPart - cre) / kFiletimeTicksPerMs) <= withinMs;
        }

        inline HWND LastFullscreenHwnd = nullptr;   // 抢前台前记录的全屏前台窗口（用于事后把前台还回去）

        // 把前台还给游戏（若仍在且已不是前台）：附加输入队列以绕过前台锁
        inline void RestoreFullscreenForeground()
        {
            HWND game = LastFullscreenHwnd;
            if (!game || !::IsWindow(game)) return;

            HWND fg = ::GetForegroundWindow();
            if (fg == game) return;

            DWORD fgTid = fg ? ::GetWindowThreadProcessId(fg, nullptr) : 0;
            DWORD ourTid = ::GetCurrentThreadId();
            bool attached = false;
            if (fgTid && fgTid != ourTid)
                attached = ::AttachThreadInput(ourTid, fgTid, TRUE) != 0;
            ::SetForegroundWindow(game);
            if (attached) ::AttachThreadInput(ourTid, fgTid, FALSE);
        }

        // 前台窗口是否真的铺满所在显示器（≥95%）：用于剔除 QUNS_BUSY/QUNS_APP 的误报
        // （启动画面、锁屏遮罩、演示模式等并不一定是游戏全屏）
        inline bool ForegroundCoversMonitor()
        {
            HWND fg = ::GetForegroundWindow();
            if (!fg || fg == ::GetDesktopWindow() || fg == ::GetShellWindow()) return false;

            RECT wr{};
            if (!::GetWindowRect(fg, &wr)) return false;

            HMONITOR mon = ::MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (!::GetMonitorInfoW(mon, &mi)) return false;

            long mw = mi.rcMonitor.right - mi.rcMonitor.left;
            long mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
            long w = wr.right - wr.left;
            long h = wr.bottom - wr.top;
            if (mw <= 0 || mh <= 0) return false;
            return w * 100 >= mw * 95 && h * 100 >= mh * 95;
        }

        // 刷新全屏状态缓存：独占全屏(3)、无边框全屏/演示(2)、Store 应用(7) 均视为全屏，
        // 但要求前台窗口真的铺满屏幕，避免启动画面/繁忙态被当成游戏。
        // out-of-context 钩子回调在“前台已切换”后才送达，故必须由轮询持续采样；
        // 同时记录当时的全屏前台窗口，供拦截后恢复前台。
        inline void UpdateFullscreenState()
        {
            QUERY_USER_NOTIFICATION_STATE q{};
            bool fs = SUCCEEDED(::SHQueryUserNotificationState(&q))
                && (q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_BUSY
#ifndef POPKILLER_WIN7
                    || q == QUNS_APP
#endif
                   )
                && ForegroundCoversMonitor();
            FullscreenGame.store(fs);

            if (fs) {
                HWND fg = ::GetForegroundWindow();
                if (fg && fg != ::GetDesktopWindow() && fg != ::GetShellWindow()) {
                    DWORD pid = 0;
                    ::GetWindowThreadProcessId(fg, &pid);
                    if (pid && pid != ::GetCurrentProcessId())
                        LastFullscreenHwnd = fg;
                }
            }
        }

        inline bool EngineActive() { return Running && !Paused && !ShuttingDown; }

        inline bool IsFocusSteal(HWND hwnd)
        {
            return GameMode && InFullscreenGame() && hwnd != LastFullscreenHwnd &&
                IsNewlyCreated(hwnd) && !IsInfraWindow(hwnd) && Match(hwnd) != kFlagWhite;
        }

        // 待确认窗口和定时器只由 WinEvent 消息线程访问。
        struct PendingBlock {
            WindowSnapshot window;
            EventVerdict verdict;
            DWORD event, eventTime, previousForeground;
            ULONGLONG nextCheck, deadline;
            unsigned retries{}, hiddenSamples{};
            DWORD hideError{}, closeError{};
            bool accepted{};
        };

        inline thread_local std::map<HWND, PendingBlock> PendingBlocks;
        inline thread_local UINT_PTR VerificationTimer{};
        inline constexpr UINT CheckIntervalMs = 250;
        inline constexpr UINT ConfirmationMs = 1000;

        inline void RequestBlock(PendingBlock& p)
        {
            if (!EngineActive() || !SameWindow(p.window)) return;
            bool game = p.verdict.reason == L"focus_steal";
            UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_HIDEWINDOW | SWP_ASYNCWINDOWPOS;
            if (!game) flags |= SWP_NOZORDER;
            ::SetLastError(ERROR_SUCCESS);
            if (::SetWindowPos(p.window.hwnd, game ? HWND_NOTOPMOST : nullptr, 0, 0, 0, 0, flags))
                p.accepted = true;
            else
                p.hideError = ::GetLastError();

            if (!EngineActive() || !SameWindow(p.window)) return;
            ::SetLastError(ERROR_SUCCESS);
            if (::PostMessageW(p.window.hwnd, WM_CLOSE, 0, 0))
                p.accepted = true;
            else
                p.closeError = ::GetLastError();
        }

        inline void BeginBlock(WindowSnapshot window, EventVerdict verdict, DWORD event,
            DWORD eventTime, DWORD previousForeground)
        {
            auto now = ::GetTickCount64();
            HWND hwnd = window.hwnd;
            auto [it, inserted] = PendingBlocks.try_emplace(hwnd, PendingBlock{ std::move(window),
                std::move(verdict), event, eventTime, previousForeground, now + CheckIntervalMs, now + ConfirmationMs });
            if (!inserted) return;
            auto& p = it->second;
            if (!VerificationTimer)
                VerificationTimer = ::SetTimer(nullptr, 0, 50, nullptr);
            if (!VerificationTimer) {
                DWORD error = ::GetLastError();
                p.verdict.action = L"failed";
                p.verdict.detail += L" | result=无法复查 | timer_error=" + std::to_wstring(error);
                WriteEventLog(p.window, event, p.verdict);
                PendingBlocks.erase(it);
                return;
            }
            RequestBlock(p);
        }

        inline bool MayRetry(PendingBlock const& p)
        {
            HWND hwnd = p.window.hwnd;
            if (!EngineActive() || !SameWindow(p.window) ||
                !PassEventFilter(hwnd, OBJID_WINDOW, CHILDID_SELF) || IsTrustedPickerHost(hwnd)) return false;
            if (p.verdict.reason == L"focus_steal") return IsFocusSteal(hwnd);
            auto current = EvaluateWindow(hwnd, p.eventTime, p.previousForeground);
            return current.shouldBlock && current.matchResult == p.verdict.matchResult;
        }

        // 每次拦截只报告一次。两次不可见采样之间至少相隔一个检查周期。
        inline bool CheckBlock(PendingBlock& p, ULONGLONG now)
        {
            if (!EngineActive()) return true;
            if (now < p.nextCheck) return false;
            p.nextCheck = now + CheckIntervalMs;
            HWND hwnd = p.window.hwnd;
            bool gone = !::IsWindow(hwnd);
            bool same = !gone && SameWindow(p.window);
            bool visible = same && ::IsWindowVisible(hwnd);
            bool cancelled = !gone && !same;
            if (same && Match(hwnd) == kFlagWhite) cancelled = true;
            if (!cancelled && visible && !p.retries &&
                p.hideError != ERROR_ACCESS_DENIED && p.closeError != ERROR_ACCESS_DENIED) {
                if (MayRetry(p)) {
                    ++p.retries;
                    p.deadline = (std::max)(p.deadline, now + 2 * CheckIntervalMs);
                    RequestBlock(p);
                    p.hiddenSamples = 0;
                    return false;
                }
                cancelled = true;
            }
            if (same && !cancelled) {
                p.hiddenSamples = visible ? 0 : p.hiddenSamples + 1;
                if (now < p.deadline) return false;
            }
            bool confirmed = p.accepted && !cancelled && (gone || p.hiddenSamples >= 2);
            auto effect = gone ? BlockEffect::Closed : BlockEffect::Hidden;
            auto& v = p.verdict;
            v.action = confirmed ? L"block" : cancelled ? L"monitor" : L"failed";
            const wchar_t* result = cancelled ? L"已停止复查" : !confirmed ? L"拦截未生效" :
                gone ? L"已关闭" : L"已隐藏";
            wchar_t handle[32]{};
            swprintf_s(handle, L"%p", static_cast<void*>(hwnd));
            v.detail += L" | result=" + std::wstring(result) + L" | hwnd=" + handle +
                L" | pid=" + std::to_wstring(p.window.pid) + L" | tid=" + std::to_wstring(p.window.tid) +
                L" | retries=" + std::to_wstring(p.retries);
            if (p.hideError) v.detail += L" | hide_error=" + std::to_wstring(p.hideError);
            if (p.closeError) v.detail += L" | close_error=" + std::to_wstring(p.closeError);
            WriteEventLog(p.window, p.event, v);
            if (confirmed && EngineActive() && v.reason != L"focus_steal")
                SafeInvoke(BlockOccurredCallback, p.window.exe, p.window.title, v.matchResult, effect);
            return true;
        }

        inline void CheckPendingBlocks()
        {
            auto now = ::GetTickCount64();
            for (auto it = PendingBlocks.begin(); it != PendingBlocks.end(); ) {
                if (CheckBlock(it->second, now)) it = PendingBlocks.erase(it);
                else ++it;
            }
            if (PendingBlocks.empty() && VerificationTimer) {
                ::KillTimer(nullptr, VerificationTimer);
                VerificationTimer = 0;
            }
        }

        inline DWORD WINAPI ThreadMain(LPVOID) {
            // 先强制建立本线程消息队列，再通知就绪：保证 Stop() 的
            // PostThreadMessageW(WM_QUIT) 不会因队列尚未建立而静默丢失。
            MSG msg;
            ::PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
            if (ReadyEvent) ::SetEvent(ReadyEvent);

            HookShow = ::SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
            HookFg = ::SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

            // 约每秒刷新一次全屏缓存（无窗口定时器，WM_TIMER 投递到本线程消息队列）
            UINT_PTR fsTimer = ::SetTimer(nullptr, 0, kFullscreenPollIntervalMs, nullptr);
            UpdateFullscreenState();

            while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (msg.message == WM_TIMER && VerificationTimer && msg.wParam == VerificationTimer) {
                    CheckPendingBlocks();
                    continue;
                }
                if (msg.message == WM_TIMER && msg.wParam == fsTimer) {
                    // 游戏模式关闭时降到 5s 一次，减少无意义的 SHQueryUserNotificationState 调用
                    static ULONGLONG lastFsPoll = 0;
                    ULONGLONG now = ::GetTickCount64();
                    if (GameMode || now - lastFsPoll >= 5000) { UpdateFullscreenState(); lastFsPoll = now; }
                    continue;
                }
                ::TranslateMessage(&msg); ::DispatchMessageW(&msg);
            }
            if (VerificationTimer) ::KillTimer(nullptr, VerificationTimer);
            PendingBlocks.clear();
            if (fsTimer) ::KillTimer(nullptr, fsTimer);
            if (HookShow) ::UnhookWinEvent(HookShow); if (HookFg) ::UnhookWinEvent(HookFg);
            HookShow = HookFg = nullptr; return 0;
        }
    }

    inline void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD idEvent, HWND hwnd,
        LONG idObject, LONG idChild, DWORD, DWORD idEventTime)
    {
        if (!detail::EngineActive()) return;
        if (!detail::PassEventFilter(hwnd, idObject, idChild)) return;
        if (detail::IsTrustedPickerHost(hwnd)) return;   // 系统选择器宿主：过滤且不记日志

        // 零尺寸窗口（非详细日志模式）先跳过，且不写去重状态：
        // 很多弹出窗口先以 0×0 触发一次 SHOW，布局完成后再 SHOW 一次，
        // 若先记去重会把随后那次真正的 SHOW 当成重复吞掉，导致漏拦。
        if (!VerboseLog) {
            RECT rc{};
            if (::GetWindowRect(hwnd, &rc) && (rc.right <= rc.left || rc.bottom <= rc.top)) return;
        }

        // 去重：同一窗口的「同一事件」50ms 内重复到达只处理一次
        // 注意：不要去重不同事件（SHOW 后紧跟 FG 不应被吞掉，否则可能漏判焦点窃取）
        {
            static thread_local HWND lastHwnd = nullptr;
            static thread_local DWORD lastEvent = 0;
            static thread_local ULONGLONG lastTick = 0;
            ULONGLONG nowTick = ::GetTickCount64();
            if (hwnd == lastHwnd && idEvent == lastEvent && nowTick - lastTick < 50) return;
            lastHwnd = hwnd;
            lastEvent = idEvent;
            lastTick = nowTick;
        }

        // 记录/取用“上一个前台进程”：用于“弹窗是否与刚在前台的进程同进程”特征
        DWORD thisPid = 0;
        DWORD ownerThread = ::GetWindowThreadProcessId(hwnd, &thisPid);
        DWORD prevFgPid = detail::LastForegroundPid.load();
        if (idEvent == EVENT_SYSTEM_FOREGROUND) detail::LastForegroundPid.store(thisPid);

        if (auto pending = detail::PendingBlocks.find(hwnd); pending != detail::PendingBlocks.end()) {
            if (detail::SameWindow(pending->second.window)) {
                pending->second.hiddenSamples = 0;
                return;
            }
            detail::PendingBlocks.erase(pending);
        }

        // 全屏游戏期间：仅当拦截引擎运行时，刚创建、非白名单的进程抢夺前台/新建可见顶层窗
        // → 焦点窃取，直接拦截（静默，不弹通知）。SHOW 分支抢在激活前隐藏，降低游戏退出全屏概率；
        // 拦截后尝试把前台还给游戏。
        // 刚进入全屏时，显示事件可能先于下一次轮询。
        if (Running.load() && GameMode && idEvent == EVENT_OBJECT_SHOW && !InFullscreenGame())
            detail::UpdateFullscreenState();
        bool game = detail::IsFocusSteal(hwnd);
        detail::EventVerdict v;
        if (game) {
            v.reason = L"focus_steal";
            v.shouldBlock = true;
        } else {
            v = detail::EvaluateWindow(hwnd, idEventTime, prevFgPid);
        }
        if (!v.shouldLog && !v.shouldBlock) return;
        auto target = detail::CaptureWindow(hwnd);
        if (!target.tid || target.pid != thisPid || target.tid != ownerThread) return;
        if (!v.shouldBlock) {
            detail::WriteEventLog(target, idEvent, v);
            return;
        }
        if (!game && LogContent) {
            auto content = WindowText::Read(hwnd);
            v.detail += content.empty() ? L" content=none" : (L" content=" + content);
        }
        if (!detail::SameWindow(target) || !::IsWindowVisible(hwnd) || detail::Match(hwnd) == kFlagWhite) return;
        detail::BeginBlock(std::move(target), std::move(v), idEvent, idEventTime, prevFgPid);
        if (game) detail::RestoreFullscreenForeground();
    }

    inline void Start()
    {
        std::lock_guard lock(detail::WorkerMutex);
        if (Running.exchange(true)) return;
        InitSelfExeName();
        HeuristicScorer::EnsureSigThread();   // 提前预热签名缓存，减少早窗口的 Unknown
        if (!detail::ReadyEvent)
            detail::ReadyEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (detail::ReadyEvent) ::ResetEvent(detail::ReadyEvent);
        detail::Worker = std::thread([] { detail::ThreadMain(nullptr); });
        StartLogWriter();
        // 等消息队列就绪（正常瞬时返回），确保随后的 Stop() 能可靠投递 WM_QUIT。
        if (detail::ReadyEvent) ::WaitForSingleObject(detail::ReadyEvent, kReadyWaitMs);
    }

    // 开启拦截的标准流程：刷新配置缓存 → 惰性加载 ML → 启动引擎
    inline void StartEngine()
    {
        SyncFromSettings();
        HeuristicML::GetInstance().Init();
        Start();
    }

    inline void Stop()
    {
        std::lock_guard lock(detail::WorkerMutex);
        if (!Running.exchange(false)) return;
        if (detail::Worker.joinable())
        {
            ::PostThreadMessageW(::GetThreadId(detail::Worker.native_handle()), WM_QUIT, 0, 0);
            detail::Worker.join();
        }
        StopLogWriter();
    }

    inline void PauseForMinutes(int minutes)
    {
        bool wasPaused = Paused.exchange(true);
        if (!wasPaused && Running.load()) Stop();

        PauseDeadlineMs.store(NowMs() + static_cast<long long>(minutes) * kMsPerMinute);
        int gen = ++PauseGen;

        std::thread([gen]() {
            while (Paused.load() && PauseGen.load() == gen && !ShuttingDown.load()) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                if (NowMs() >= PauseDeadlineMs.load()) {
                    bool expected = true;
                    if (Paused.compare_exchange_strong(expected, false)) {
                        if (!ShuttingDown.load() && AppSettings::ReadInt(L"Blocker", L"Enabled", 0) == 1) {
                            Start();
                        }
                    }
                    return;
                }
            }
            }).detach();
    }

    inline void ResumeNow()
    {
        if (Paused.exchange(false)) {
            ++PauseGen;
            if (!ShuttingDown.load() && AppSettings::ReadInt(L"Blocker", L"Enabled", 0) == 1) {
                Start();
            }
        }
    }
}
