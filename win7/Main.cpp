#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <future>
#include <iterator>
#include <sstream>
#include "AppResources.h"
#include "AppUpdate.h"
#include "AutoStart.h"
#include "CommunityDownload.h"
#include "ExceptionLog.h"
#include "RuleEditor.h"
#include "TrayIcon.h"
#include "WindowPicker.h"
#include "LabelStorage.h"

namespace
{
    namespace Blocker = PopupBlocker;

    constexpr wchar_t WindowClass[] = L"PopKiller.Win7";
    constexpr UINT ShowNotification = WM_APP + 2;
    constexpr UINT_PTR RefreshTimer = 1;

    enum Page { Home, Rules, Log, Settings, Updates };
    enum Control
    {
        Tabs = 1000, Status, Toggle, CommunityStatus, RetryCommunity,
        RuleSearch, RuleList, NewRule, EditRule, DeleteRule, ToggleRule, PickWindow, ImportRules, ExportRules,
        RestoreRules, LogSearch, LogFilter, LogList, ReloadLog, ClearLog, WhitelistProcess, LogDetails,
        AutoStartCombo, CloseBehavior, HeuristicMode, Threshold, SaveThreshold, ModelVersion,
        ForceBlock, GameMode, DetailedLog, LogContent, Notification, MachineLearning, CommunityRules,
        UpdateVersion, UpdateStatus, UpdateResult, UpdateCheck, UpdateApply, UpdateAuto, UpdateReleases,
        RuleFileStatus, ReloadRuleFiles, AdvancedAdd, DragPick, PickList, MarkPopup, MarkMistake
    };

    constexpr wchar_t BlockerSection[] = L"Blocker";

    struct Setting
    {
        Control id;
        wchar_t const* label;
        wchar_t const* key;
        int initial;
    };

    constexpr Setting SettingsChecks[] = {
        { ForceBlock, L"强制拦截", L"ForceBlock", 0 },
        { GameMode, L"游戏模式", L"GameMode", 0 },
        { DetailedLog, L"详细日志", L"VerboseLog", 0 },
        { LogContent, L"记录弹窗正文", L"LogContent", 0 },
        { Notification, L"拦截通知", L"ToastNotify", 1 },
        { MachineLearning, L"机器学习识别", L"MLHeuristic", 0 },
        { CommunityRules, L"启用社区规则", L"CommunityRulesEnabled", 1 },
    };

    struct Placement
    {
        HWND control;
        Page page;
        int x, y, width, height;
    };

    struct LogRow
    {
        std::wstring line;
        std::wstring exe;
    };

    class MainWindow
    {
    public:
        HWND window{};
        HFONT font{};
        UINT dpi = 96;

        ~MainWindow()
        {
            if (font) ::DeleteObject(font);
        }

        int Scale(int value) const { return ::MulDiv(value, dpi, 96); }
        HWND Get(int id) const { return ::GetDlgItem(window, id); }

        bool Initialize()
        {
            dpi = WindowDpi(window);
            NONCLIENTMETRICSW metrics{};
            metrics.cbSize = sizeof(metrics);
            if (::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0))
                font = ::CreateFontIndirectW(&metrics.lfMessageFont);

            HWND tabs = Child(WC_TABCONTROLW, L"", WS_VISIBLE | WS_TABSTOP, Tabs);
            if (!tabs) return false;
            for (auto label : { L"主页", L"弹窗拦截", L"拦截日志", L"设置", L"更新" })
            {
                TCITEMW item{};
                item.mask = TCIF_TEXT;
                item.pszText = const_cast<wchar_t*>(label);
                TabCtrl_InsertItem(tabs, TabCtrl_GetItemCount(tabs), &item);
            }

            BuildHome();
            BuildRules();
            BuildLog();
            BuildSettings();
            BuildUpdates();
            if (std::any_of(placements.begin(), placements.end(),
                [](auto const& item) { return !item.control; })) return false;

            TrayIcon::Init(window);
            TrayIcon::KeepVisible = true;
            TrayIcon::OnExitRequested = [this] { ::DestroyWindow(window); };
            TrayIcon::OnBalloonClicked = [this] { SelectPage(Log); };
            TrayIcon::OnUpdateBalloonClicked = [this] { SelectPage(Updates); };
            AppUpdate::Start();
            Blocker::BlockOccurredCallback = [this](std::wstring const& exe, std::wstring const& title, int, Blocker::BlockEffect effect) {
                if (!Blocker::ToastNotify) return;
                auto now = ::GetTickCount64();
                std::lock_guard lock(notificationMutex);
                if (now - lastNotification < 3000 && lastNotification != 0) return;
                lastNotification = now;
                notificationText = effect == Blocker::BlockEffect::Closed ? L"已关闭弹窗 · " : L"已隐藏弹窗 · ";
                notificationText += exe + (title.empty() ? L"" : L" · " + title);
                ::PostMessageW(window, ShowNotification, 0, 0);
            };

            if (Enabled()) Blocker::StartEngine();
            else Blocker::SyncFromSettings();
            TrayIcon::Add();
            taskbarCreated = ::RegisterWindowMessageW(L"TaskbarCreated");
            ::SetTimer(window, RefreshTimer, 500, nullptr);
            SelectPage(Home);
            if (CommunityEnabled())
            {
                if (Blocker::ShouldFetchCommunityRules()) FetchCommunity();
                else SetCommunityStatus(Blocker::CommunityRulesStatusText());
            }
            else SetCommunityStatus(L"社区规则已关闭。");
            return true;
        }

        void Layout()
        {
            RECT bounds{};
            ::GetClientRect(window, &bounds);
            ::MoveWindow(Get(Tabs), Scale(12), Scale(10), (std::max)(0L, bounds.right - Scale(24)), Scale(30), TRUE);
            for (auto const& item : placements)
            {
                int x = Scale(item.x), y = Scale(item.y);
                int w = item.width < 0 ? bounds.right - x + Scale(item.width) : Scale(item.width);
                int h = item.height < 0 ? bounds.bottom - y + Scale(item.height) : Scale(item.height);
                ::MoveWindow(item.control, x, y, (std::max)(0, w), (std::max)(0, h), TRUE);
            }
        }

        void SelectPage(Page page)
        {
            TabCtrl_SetCurSel(Get(Tabs), page);
            for (auto const& placement : placements)
                ::ShowWindow(placement.control, placement.page == page ? SW_SHOW : SW_HIDE);
            switch (page)
            {
            case Home: RefreshStatus(); break;
            case Rules: ApplyAddMode(); Blocker::ReloadRules(); RefreshRules(); break;
            case Log: RefreshLog(); break;
            case Settings: RefreshSettings(); break;
            case Updates: RefreshUpdate(); break;
            }
            Layout();
        }

        bool Notify(NMHDR const& event)
        {
            if (event.idFrom == Tabs && event.code == TCN_SELCHANGE)
            {
                SelectPage(static_cast<Page>(TabCtrl_GetCurSel(Get(Tabs))));
                return true;
            }
            if (event.code == NM_DBLCLK && event.idFrom == RuleList) { EditSelectedRule(); return true; }
            if (event.code == NM_DBLCLK && event.idFrom == LogList) { ShowLogDetails(); return true; }
            return false;
        }

        bool Command(int id, int event)
        {
            if (event == EN_CHANGE)
            {
                if (id == RuleSearch) RefreshRules();
                if (id == LogSearch) RefreshLog();
                return true;
            }
            if (event == CBN_SELCHANGE)
            {
                if (id == LogFilter) RefreshLog();
                if (id == AutoStartCombo && Selection(Get(id)) >= 0) {
                    auto change = AutoStart::SetMode(static_cast<AutoStart::StartupMode>(Selection(Get(id))), window);
                    ::SendMessageW(Get(id), CB_SETCURSEL, static_cast<int>(change.mode), 0);
                    if (!change.result) Inform(AutoStart::Message(change.result));
                }
                if (id == HeuristicMode)
                {
                    int mode = Selection(Get(id));
                    AppSettings::WriteInt(BlockerSection, L"HeuristicMode", mode);
                    Blocker::HeuristicMode = mode;
                }
                if (id == CloseBehavior) AppSettings::WriteInt(L"UI", L"CloseBehavior", Selection(Get(id)));
                return true;
            }
            if (event != BN_CLICKED) return false;

            for (auto const& setting : SettingsChecks)
            {
                if (id == setting.id)
                {
                    SetPreference(setting, IsChecked(id));
                    return true;
                }
            }
            switch (id)
            {
            case Toggle: TrayIcon::ToggleBlocker(); RefreshStatus(); break;
            case RetryCommunity: FetchCommunity(); break;
            case RestoreRules: RestoreCommunityRules(); break;
            case ReloadRuleFiles:
                if (Blocker::ReloadRules() && CommunityEnabled() && Blocker::ShouldFetchCommunityRules())
                    FetchCommunity();
                RefreshRules();
                break;
            case AdvancedAdd:
                AppSettings::WriteInt(BlockerSection, L"AddRuleAdvanced", IsChecked(AdvancedAdd));
                ApplyAddMode();
                break;
            case MarkPopup: case MarkMistake: MarkLog(id == MarkPopup); break;
            case NewRule: SaveRule({}); break;
            case EditRule: EditSelectedRule(); break;
            case DeleteRule: ChangeSelectedRule(true); break;
            case ToggleRule: ChangeSelectedRule(false); break;
            case PickWindow: PickRuleWindow(); break;
            case ImportRules: TransferRules(false); break;
            case ExportRules: TransferRules(true); break;
            case ReloadLog: RefreshLog(); break;
            case ClearLog:
            {
                auto day = DailyLogs::Today();
                if (::MessageBoxW(window, L"要清空当天的拦截日志吗？", L"PopKiller", MB_YESNO | MB_ICONQUESTION) == IDYES)
                {
                    Blocker::ClearLog(day);
                    RefreshLog();
                }
                break;
            }
            case WhitelistProcess: AddLogProcessToWhitelist(); break;
            case LogDetails: ShowLogDetails(); break;
            case SaveThreshold: SaveHeuristicThreshold(); break;
            case UpdateCheck: AppUpdate::CheckNow(); RefreshUpdate(); break;
            case UpdateApply: AppUpdate::UpdateNow(); RefreshUpdate(); break;
            case UpdateAuto: AppUpdate::SetAutomatic(IsChecked(id)); RefreshUpdate(); break;
            case UpdateReleases: AppUpdate::OpenReleases(); RefreshUpdate(); break;
            default: return false;
            }
            return true;
        }

        void Tick()
        {
            if (AppUpdate::Tick(TrayIcon::Visible && !::IsWindowVisible(window), [](auto const& version) {
                return TrayIcon::Notify(L"PopKiller 有新版本", L"可在更新页安装版本 " + version + L"。", true);
                }))
            {
                ::DestroyWindow(window);
                return;
            }
            if (TabCtrl_GetCurSel(Get(Tabs)) == Updates) RefreshUpdate();

            auto now = ::GetTickCount64();
            if (now - lastLogMaintenance >= 60000)
            {
                lastLogMaintenance = now;
                DailyLogs::Maintain();
            }
            if (TabCtrl_GetCurSel(Get(Tabs)) == Log && logDay != DailyLogs::Today())
                RefreshLog();

            bool paused = Blocker::Paused.load();
            bool enabled = Enabled();
            if (paused != shownPaused || enabled != shownEnabled)
            {
                RefreshStatus();
                TrayIcon::UpdateTrayState();
            }

            if (!communityResult.valid() ||
                communityResult.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;

            try
            {
                auto result = communityResult.get();
                if (!CommunityEnabled()) return;
                if (!result.error.empty()) SetCommunityStatus(result.error);
                else
                {
                    std::wstring message;
                    if (Blocker::MergeCommunityRules(result.body, message))
                    {
                        SetCommunityStatus(L"社区规则已更新，新增 " + message + L" 条。");
                        RefreshRules();
                    }
                    else SetCommunityStatus(L"社区规则更新失败：" + message);
                }
            }
            catch (...)
            {
                SetCommunityStatus(L"社区规则下载失败。");
            }
        }

        void Close()
        {
            int behavior = AppSettings::ReadInt(L"UI", L"CloseBehavior", 0);
            if (behavior == 0 || behavior == -1)
            {
                int choice = ::MessageBoxW(window, L"选择“是”最小化到托盘，选择“否”退出 PopKiller。",
                    L"关闭 PopKiller", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON1);
                if (choice == IDCANCEL) return;
                behavior = choice == IDYES ? 2 : 1;
            }
            if (behavior == 2) TrayIcon::HideToTray();
            else ::DestroyWindow(window);
        }

        void Shutdown()
        {
            Blocker::ShuttingDown.store(true);
            Blocker::Stop();
            Blocker::FlushLog();
            WindowPicker::Cancel();
            TrayIcon::OnExitRequested = nullptr;
            TrayIcon::OnBalloonClicked = nullptr;
            TrayIcon::OnUpdateBalloonClicked = nullptr;
            TrayIcon::Remove();
        }

        bool ShellRestarted(UINT message)
        {
            if (!taskbarCreated || message != taskbarCreated) return false;
            TrayIcon::Visible = false;
            TrayIcon::Add();
            return true;
        }

        void NotifyBlock()
        {
            std::wstring text;
            {
                std::lock_guard lock(notificationMutex);
                text.swap(notificationText);
            }
            if (!text.empty()) TrayIcon::Notify(L"PopKiller", text);
        }

    private:
        std::vector<Placement> placements;
        std::vector<Blocker::Rule> visibleRules;
        std::vector<LogRow> visibleLog;
        std::future<CommunityDownload::Result> communityResult;
        std::mutex notificationMutex;
        std::wstring notificationText;
        ULONGLONG lastNotification{};
        UINT taskbarCreated{};
        ULONGLONG lastLogMaintenance = ::GetTickCount64();
        DailyLogs::Day logDay{};
        bool shownPaused = false;
        bool shownEnabled = false;

        HWND Child(wchar_t const* type, wchar_t const* label, DWORD style, int id, DWORD ex = 0)
        {
            auto control = ::CreateWindowExW(ex, type, label, WS_CHILD | style, 0, 0, 0, 0,
                window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), ::GetModuleHandleW(nullptr), nullptr);
            if (font) ::SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            return control;
        }

        HWND Add(Page page, wchar_t const* type, wchar_t const* label, DWORD style, int id,
            int x, int y, int width, int height, DWORD ex = 0)
        {
            HWND control = Child(type, label, style, id, ex);
            placements.push_back({ control, page, x, y, width, height });
            return control;
        }

        void Label(Page page, wchar_t const* text, int id, int x, int y, int width, int height = 22)
        {
            Add(page, L"STATIC", text, SS_LEFT, id, x, y, width, height);
        }

        void Button(Page page, wchar_t const* text, int id, int x, int y, int width, DWORD style = BS_PUSHBUTTON)
        {
            Add(page, L"BUTTON", text, WS_TABSTOP | style, id, x, y, width, 26);
        }

        void Combo(Page page, std::initializer_list<wchar_t const*> entries, int id, int x, int y, int width)
        {
            HWND combo = Add(page, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                id, x, y, width, 180);
            for (auto entry : entries) ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry));
            ::SendMessageW(combo, CB_SETCURSEL, 0, 0);
        }

        void List(Page page, int id, std::initializer_list<std::pair<wchar_t const*, int>> columns, int y)
        {
            HWND list = Add(page, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                id, 16, y, -16, -16, WS_EX_CLIENTEDGE);
            ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
            int index = 0;
            for (auto const& [name, width] : columns)
            {
                LVCOLUMNW column{};
                column.mask = LVCF_TEXT | LVCF_WIDTH;
                column.pszText = const_cast<wchar_t*>(name);
                column.cx = Scale(width);
                ListView_InsertColumn(list, index++, &column);
            }
        }

        static void InsertRow(HWND list, int index, std::initializer_list<std::wstring> cells)
        {
            auto cell = cells.begin();
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = index;
            item.pszText = const_cast<wchar_t*>(cell->c_str());
            int row = ListView_InsertItem(list, &item);
            if (row < 0) return;
            for (int column = 1; ++cell != cells.end(); ++column)
            {
                ListView_SetItemText(list, row, column, const_cast<wchar_t*>(cell->c_str()));
            }
        }

        void BuildHome()
        {
            Label(Home, L"", Status, 16, 56, -18);
            Button(Home, L"启用拦截", Toggle, 16, 88, 135);
            Label(Home, L"", CommunityStatus, 16, 135, -18, 48);
            Button(Home, L"检查社区规则", RetryCommunity, 16, 188, 135);
            Label(Home, L"Windows 7 SP1 x64 兼容版", 0, 16, 236, -18);
        }

        static LRESULT CALLBACK DragProc(HWND button, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
        {
            if (msg == WM_LBUTTONDOWN)
            {
                ::SetFocus(button);
                reinterpret_cast<MainWindow*>(data)->PickRuleWindow(true);
                return 0;
            }
            return ::DefSubclassProc(button, msg, wp, lp);
        }

        void ApplyAddMode()
        {
            bool advanced = IsChecked(AdvancedAdd);
            ::ShowWindow(Get(NewRule), advanced ? SW_SHOW : SW_HIDE);
            ::ShowWindow(Get(PickList), advanced ? SW_HIDE : SW_SHOW);
            ::ShowWindow(Get(DragPick), advanced ? SW_HIDE : SW_SHOW);
        }

        void BuildRules()
        {
            Label(Rules, L"搜索规则", 0, 16, 54, 76);
            Add(Rules, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, RuleSearch, 94, 50, -16, 25, WS_EX_CLIENTEDGE);
            Button(Rules, L"高级模式", AdvancedAdd, 16, 87, 92, BS_AUTOCHECKBOX);
            SetChecked(AdvancedAdd, AppSettings::ReadInt(BlockerSection, L"AddRuleAdvanced", 0) == 1);
            Button(Rules, L"添加规则", NewRule, 116, 87, 93);
            Combo(Rules, { L"黑名单", L"白名单" }, PickList, 116, 87, 93);
            Button(Rules, L"拖动选取窗口", DragPick, 215, 87, 122);
            ::SetWindowSubclass(Get(DragPick), DragProc, 1, reinterpret_cast<DWORD_PTR>(this));
            Button(Rules, L"点击选取窗口", PickWindow, 343, 87, 122);
            Button(Rules, L"编辑", EditRule, 16, 122, 65);
            Button(Rules, L"删除", DeleteRule, 87, 122, 65);
            Button(Rules, L"启用或停用", ToggleRule, 158, 122, 95);
            Button(Rules, L"导入", ImportRules, 259, 122, 65);
            Button(Rules, L"导出", ExportRules, 330, 122, 65);
            Button(Rules, L"恢复社区规则", RestoreRules, 401, 122, 118);
            Button(Rules, L"重新读取规则", ReloadRuleFiles, 16, 157, 128);
            Label(Rules, L"", RuleFileStatus, 151, 157, -16, 41);
            List(Rules, RuleList, { { L"名单", 76 }, { L"状态", 63 }, { L"来源", 64 }, { L"匹配条件", 575 } }, 201);
        }

        void BuildLog()
        {
            Label(Log, L"搜索日志", 0, 16, 54, 75);
            Add(Log, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, LogSearch, 94, 50, -16, 25, WS_EX_CLIENTEDGE);
            Combo(Log, { L"全部记录", L"仅拦截", L"仅放行", L"仅监控", L"拦截未生效" }, LogFilter, 16, 87, 112);
            Button(Log, L"刷新", ReloadLog, 134, 87, 65);
            Button(Log, L"查看详情", LogDetails, 205, 87, 83);
            Button(Log, L"进程加入白名单", WhitelistProcess, 294, 87, 131);
            Button(Log, L"清空", ClearLog, 431, 87, 65);
            Button(Log, L"标记为弹窗", MarkPopup, 16, 122, 108);
            Button(Log, L"标记为误关", MarkMistake, 130, 122, 108);
            List(Log, LogList, { { L"时间", 155 }, { L"动作", 68 }, { L"标注", 65 }, { L"进程", 135 }, { L"窗口标题", 360 } }, 158);
        }

        void BuildSettings()
        {
            Label(Settings, L"开机自启", 0, 16, 51, 96);
            Combo(Settings, { L"关闭", L"普通自启", L"管理员自启" }, AutoStartCombo, 112, 46, 176);
            for (size_t index = 0; index < std::size(SettingsChecks); ++index)
            {
                auto const& setting = SettingsChecks[index];
                int x = index < 4 ? 16 : 264;
                int y = 82 + static_cast<int>(index % 4) * 30;
                Button(Settings, setting.label, setting.id, x, y, 210, BS_AUTOCHECKBOX);
            }
            Label(Settings, L"关闭窗口", 0, 16, 213, 90);
            Combo(Settings, { L"每次询问", L"退出程序", L"最小化到托盘" }, CloseBehavior, 112, 208, 176);
            Label(Settings, L"启发式模式", 0, 16, 248, 90);
            Combo(Settings, { L"关闭", L"仅记录", L"自动拦截" }, HeuristicMode, 112, 243, 176);
            Label(Settings, L"启发式阈值", 0, 16, 283, 90);
            HWND threshold = Add(Settings, L"EDIT", L"", WS_TABSTOP | ES_NUMBER, Threshold,
                112, 278, 62, 25, WS_EX_CLIENTEDGE);
            ::SendMessageW(threshold, EM_SETLIMITTEXT, 3, 0);
            Button(Settings, L"应用阈值", SaveThreshold, 182, 277, 106);
            Label(Settings, (std::wstring(L"内置模型 ") + EmbeddedModels::Version +
                L" · 随安装包更新").c_str(), ModelVersion, 16, 321, -16);
        }

        void BuildUpdates()
        {
            Label(Updates, L"", UpdateVersion, 16, 56, -16);
            Label(Updates, L"", UpdateStatus, 16, 87, -16, 44);
            Label(Updates, L"", UpdateResult, 16, 134, -16, 44);
            Button(Updates, L"检查更新", UpdateCheck, 16, 186, 100);
            Button(Updates, L"立即更新", UpdateApply, 126, 186, 105);
            Button(Updates, L"查看更新内容", UpdateReleases, 241, 186, 105);
            Button(Updates, L"托盘后台自动更新", UpdateAuto, 16, 229, 174, BS_AUTOCHECKBOX);
            Label(Updates, L"隐藏到托盘时安装新版。Windows 可能要求管理员授权。", 0, 16, 268, -16, 44);
        }

        bool Enabled() const { return AppSettings::ReadInt(BlockerSection, L"Enabled", 0) == 1; }
        bool CommunityEnabled() const { return AppSettings::ReadInt(BlockerSection, L"CommunityRulesEnabled", 1) == 1; }
        void Inform(std::wstring const& text) const
        {
            ::MessageBoxW(window, text.c_str(), L"PopKiller", MB_OK | MB_ICONINFORMATION);
        }

        void SetText(int id, std::wstring const& text) const { ::SetWindowTextW(Get(id), text.c_str()); }
        static int Selection(HWND combo) { return static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0)); }
        bool IsChecked(int id) const { return ::SendMessageW(Get(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
        void SetChecked(int id, bool checked) const { ::SendMessageW(Get(id), BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0); }

        void RefreshStatus()
        {
            shownEnabled = Enabled();
            shownPaused = Blocker::Paused.load();
            auto status = shownPaused ? L"弹窗拦截已暂停" : shownEnabled ? L"弹窗拦截正在运行" : L"弹窗拦截已关闭";
            SetText(Status, std::wstring(status) + (IsProcessElevated() ? L" · 管理员" : L" · 普通用户"));
            SetText(Toggle, shownEnabled ? L"关闭拦截" : L"启用拦截");
        }

        void RefreshSettings()
        {
            ::SendMessageW(Get(AutoStartCombo), CB_SETCURSEL, static_cast<int>(AutoStart::Mode()), 0);
            for (auto const& setting : SettingsChecks)
                SetChecked(setting.id, AppSettings::ReadInt(BlockerSection, setting.key, setting.initial) == 1);
            ::SendMessageW(Get(CloseBehavior), CB_SETCURSEL,
                std::clamp(AppSettings::ReadInt(L"UI", L"CloseBehavior", 0), 0, 2), 0);
            ::SendMessageW(Get(HeuristicMode), CB_SETCURSEL, std::clamp(Blocker::HeuristicMode.load(), 0, 2), 0);
            SetText(Threshold, std::to_wstring(Blocker::HeuristicThreshold.load()));
        }

        void RefreshUpdate()
        {
            auto view = AppUpdate::GetView();
            SetText(UpdateVersion, L"当前版本 " + view.version);
            SetText(UpdateStatus, view.status);
            SetText(UpdateResult, view.result);
            ::EnableWindow(Get(UpdateCheck), view.canCheck);
            ::EnableWindow(Get(UpdateApply), view.canInstall);
            ::EnableWindow(Get(UpdateAuto), view.installed);
            SetChecked(UpdateAuto, view.automatic);
        }

        void SetPreference(Setting const& setting, bool on)
        {
            AppSettings::WriteInt(BlockerSection, setting.key, on ? 1 : 0);
            if (setting.id != CommunityRules)
            {
                Blocker::ReadPreferences();
                return;
            }
            if (on)
            {
                FetchCommunity();
                return;
            }
            if (!Blocker::MutateRules([](auto& rules, auto&) {
                rules.erase(std::remove_if(rules.begin(), rules.end(),
                    [](auto const& rule) { return rule.fromCommunity; }), rules.end());
            }))
            {
                AppSettings::WriteInt(BlockerSection, setting.key, 1);
                SetChecked(setting.id, true);
                Inform(L"无法保存 rules.json。");
                return;
            }
            SetCommunityStatus(L"社区规则已关闭。");
            RefreshRules();
        }

        void SaveHeuristicThreshold()
        {
            auto text = RuleEditor::Text(Get(Threshold));
            if (text.empty()) { Inform(L"请输入 0 至 100 的分数。"); return; }
            int value = std::clamp(_wtoi(text.c_str()), 0, 100);
            AppSettings::WriteInt(BlockerSection, L"HeuristicThreshold", value);
            Blocker::HeuristicThreshold = value;
            SetText(Threshold, std::to_wstring(value));
        }

        void SetCommunityStatus(std::wstring const& text)
        {
            SetText(CommunityStatus, text);
            ::EnableWindow(Get(RetryCommunity), CommunityEnabled() && !communityResult.valid());
        }

        void FetchCommunity()
        {
            if (!CommunityEnabled() || communityResult.valid()) return;
            if (auto error = Blocker::RuleLoadError(); !error.empty()) {
                SetCommunityStatus(error);
                return;
            }
            try
            {
                // 下载线程只负责验证并返回字节。规则提交在窗口线程完成。
                std::packaged_task<CommunityDownload::Result()> task(CommunityDownload::Run);
                auto result = task.get_future();
                std::thread(std::move(task)).detach();
                communityResult = std::move(result);
                SetCommunityStatus(L"正在检查社区规则…");
            }
            catch (...)
            {
                SetCommunityStatus(L"无法启动社区规则下载。");
            }
        }

        void RestoreCommunityRules()
        {
            if (!CommunityEnabled()) { Inform(L"请先在设置中启用社区规则。"); return; }
            if (!Blocker::MutateRules([](auto&, auto& removed) { removed.clear(); }))
            {
                Inform(L"无法保存 rules.json。");
                return;
            }
            FetchCommunity();
        }

        static void RestoreScroll(HWND list, int top)
        {
            RECT row{};
            if (top > 0 && ListView_GetItemRect(list, 0, &row, LVIR_BOUNDS))
                ListView_Scroll(list, 0, (top - ListView_GetTopIndex(list)) * (row.bottom - row.top));
        }

        void RefreshRules(std::wstring editedKey = {})
        {
            HWND list = Get(RuleList);
            if (!list) return;
            int top = ListView_GetTopIndex(list);
            auto error = Blocker::RuleLoadError();
            SetText(RuleFileStatus, error.empty() ? L"" : error + L" 规则编辑和社区同步已暂停。");
            ::ShowWindow(Get(ReloadRuleFiles), error.empty() ? SW_HIDE : SW_SHOW);
            auto query = Blocker::Lower(RuleEditor::Text(Get(RuleSearch)));
            int selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
            std::wstring selectionKey = selected >= 0 && static_cast<size_t>(selected) < visibleRules.size() ?
                Blocker::RuleKey(visibleRules[selected]) : L"";
            if (!editedKey.empty()) selectionKey = editedKey;
            std::vector<Blocker::Rule> snapshot;
            {
                std::lock_guard lock(Blocker::RulesMutex);
                snapshot = Blocker::Rules;
                ::EnableWindow(Get(RestoreRules), !Blocker::CommunityRemoved.empty());
            }
            visibleRules.clear();
            ::SendMessageW(list, WM_SETREDRAW, FALSE, 0);
            ListView_DeleteAllItems(list);
            for (auto& rule : snapshot)
            {
                auto description = RuleEditor::Describe(rule);
                if (!rule.comment.empty()) description += L"（" + rule.comment + L"）";
                auto listType = rule.isWhitelist ? L"白名单" : L"黑名单";
                auto origin = rule.fromCommunity ? L"社区" : L"本地";
                if (!query.empty() && Blocker::Lower(description + L" " + listType + L" " + origin).find(query) == std::wstring::npos)
                    continue;
                int row = static_cast<int>(visibleRules.size());
                InsertRow(list, row, { listType, rule.enabled ? L"启用" : L"停用", origin, description });
                if (Blocker::RuleKey(rule) == selectionKey)
                {
                    ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                }
                visibleRules.push_back(std::move(rule));
            }
            RestoreScroll(list, top);
            ::SendMessageW(list, WM_SETREDRAW, TRUE, 0);
            ::InvalidateRect(list, nullptr, TRUE);
        }

        int SelectedRule() const { return ListView_GetNextItem(Get(RuleList), -1, LVNI_SELECTED); }

        void EditSelectedRule()
        {
            int index = SelectedRule();
            if (index < 0) { Inform(L"请先选择一条规则。"); return; }
            auto rule = visibleRules[index];
            SaveRule(rule, Blocker::RuleKey(rule));
        }

        void SaveRule(Blocker::Rule rule, std::wstring const& oldKey = {})
        {
            if (!RuleEditor::Edit(window, rule)) return;
            StoreRule(std::move(rule), oldKey);
        }

        void StoreRule(Blocker::Rule rule, std::wstring const& oldKey = {})
        {
            rule.fromCommunity = false;
            auto key = Blocker::RuleKey(rule);
            bool duplicate = false;
            bool missing = false;
            bool saved = Blocker::MutateRules([&](auto& rules, auto& removed) {
                auto target = std::find_if(rules.begin(), rules.end(),
                    [&](auto const& existing) { return Blocker::RuleKey(existing) == oldKey; });
                missing = target == rules.end() && !oldKey.empty();
                duplicate = std::any_of(rules.begin(), rules.end(), [&](auto const& existing) {
                    auto existingKey = Blocker::RuleKey(existing);
                    return existingKey == key && existingKey != oldKey;
                });
                if (missing || duplicate) return;
                if (target == rules.end()) rules.push_back(rule);
                else
                {
                    if (target->fromCommunity) removed.push_back(oldKey);
                    *target = rule;
                }
            });
            if (!saved) Inform(L"无法保存 rules.json。");
            else if (duplicate) Inform(L"已存在相同的规则。");
            else if (missing) Inform(L"原规则已被移除，请刷新后再试。");
            RefreshRules(saved && !missing && !duplicate && !oldKey.empty() ? key : L"");
        }

        void ChangeSelectedRule(bool remove)
        {
            int index = SelectedRule();
            if (index < 0) { Inform(L"请先选择一条规则。"); return; }
            auto key = Blocker::RuleKey(visibleRules[index]);
            if (remove && ::MessageBoxW(window, L"要删除所选规则吗？", L"PopKiller",
                MB_YESNO | MB_ICONQUESTION) != IDYES) return;
            if (!Blocker::MutateRules([&](auto& rules, auto& removed) {
                auto target = std::find_if(rules.begin(), rules.end(),
                    [&](auto const& rule) { return Blocker::RuleKey(rule) == key; });
                if (target == rules.end()) return;
                if (remove)
                {
                    if (target->fromCommunity) removed.push_back(key);
                    rules.erase(target);
                }
                else target->enabled = !target->enabled;
            })) Inform(L"无法保存 rules.json。");
            RefreshRules();
        }

        void PickRuleWindow(bool drag = false)
        {
            WindowPicker::Start(window, [this](WindowPicker::PickResult picked) {
                if (!picked.hwnd) { Inform(L"目标窗口已失效，请重新选取。"); return; }
                Blocker::Rule rule;
                if (!IsChecked(AdvancedAdd))
                {
                    if (picked.exe.empty()) { Inform(L"无法识别进程，请改用高级模式。"); return; }
                    rule.isWhitelist = Selection(Get(PickList)) == 1;
                    auto prompt = picked.judgement + L"\n进程精确匹配 " + picked.exe +
                        L"\n将此进程的所有窗口加入" + (rule.isWhitelist ? L"白名单" : L"黑名单") + L"？";
                    if (::MessageBoxW(window, prompt.c_str(), L"添加规则",
                        MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDOK) return;
                    rule.conditions.push_back({ Blocker::RuleField::Exe, Blocker::MatchMode::Exact,
                        Blocker::Lower(picked.exe) });
                    StoreRule(std::move(rule));
                    return;
                }
                Inform(picked.judgement);
                using Field = Blocker::RuleField;
                for (auto const& [field, value] : { std::pair{ Field::Exe, &picked.exe },
                    { Field::Path, &picked.processPath }, { Field::Title, &picked.title }, { Field::Class, &picked.className } })
                {
                    if (!value->empty())
                        rule.conditions.push_back({ field, Blocker::MatchMode::Exact, Blocker::Lower(*value) });
                }
                SaveRule(std::move(rule));
            }, drag);
        }

        void TransferRules(bool exporting)
        {
            wchar_t file[32768]{};
            if (exporting) wcscpy_s(file, L"PopKiller-rules.json");
            OPENFILENAMEW dialog{};
            dialog.lStructSize = sizeof(dialog);
            dialog.hwndOwner = window;
            dialog.lpstrFilter = L"JSON 文件 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
            dialog.lpstrFile = file;
            dialog.nMaxFile = static_cast<DWORD>(std::size(file));
            dialog.lpstrDefExt = L"json";
            dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                (exporting ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
            if (!(exporting ? ::GetSaveFileNameW(&dialog) : ::GetOpenFileNameW(&dialog))) return;

            if (exporting)
            {
                std::wstring destination(file);
                if (::CompareStringOrdinal(destination.c_str(), -1, Blocker::RulesPath().c_str(), -1, TRUE) == CSTR_EQUAL)
                {
                    Inform(L"请选择单独的导出文件。");
                    return;
                }
                std::string content;
                {
                    std::lock_guard lock(Blocker::RulesMutex);
                    content = Blocker::SerializeRules(Blocker::Rules, Blocker::CommunityRemoved);
                }
                Inform(Blocker::WriteUtf8StringToFile(file, content) ? L"规则已导出。" : L"无法写入导出文件。");
                return;
            }

            std::string content;
            std::vector<Blocker::Rule> imported;
            if (!Blocker::ReadFileToUtf8String(file, content) || !Blocker::ParseRulesFromJsonString(content, imported))
            {
                Inform(L"无法读取规则 JSON 文件。");
                return;
            }
            size_t added = 0;
            if (!Blocker::ImportLocalRules(imported, added)) Inform(L"无法保存 rules.json。");
            else Inform(L"已导入 " + std::to_wstring(added) + L" 条规则，跳过 " +
                std::to_wstring(imported.size() - added) + L" 条重复规则。");
            RefreshRules();
        }

        void MarkLog(bool popup)
        {
            int selected = ListView_GetNextItem(Get(LogList), -1, LVNI_SELECTED);
            if (selected < 0 || static_cast<size_t>(selected) >= visibleLog.size())
            {
                Inform(L"请先选中一条日志。");
                return;
            }
            std::map<std::wstring, SampleLabels::Sample> labels;
            SampleLabels::Load(labels);
            auto const& line = visibleLog[selected].line;
            auto sample = SampleLabels::ParseLine(line);
            sample.label = popup ? L"popup" : L"notpopup";
            labels[line] = std::move(sample);
            if (!SampleLabels::Save(labels)) Inform(L"无法保存标注。");
            else RefreshLog();
        }

        void RefreshLog()
        {
            HWND list = Get(LogList);
            if (!list) return;
            Blocker::FlushLog();
            auto day = DailyLogs::Today();
            auto path = Blocker::LogPath(day);
            std::string bytes;
            if (!Blocker::ReadFileToUtf8String(path, bytes, FILE_SHARE_READ | FILE_SHARE_WRITE) &&
                ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES && logDay == day) return;
            logDay = day;
            std::wistringstream stream(Blocker::Utf8ToWString(bytes));
            std::vector<LogRow> rows;
            std::wstring line;
            auto filter = Selection(Get(LogFilter));
            auto query = Blocker::Lower(RuleEditor::Text(Get(LogSearch)));
            while (std::getline(stream, line))
            {
                if (!line.empty() && line.back() == L'\r') line.pop_back();
                if (line.size() < 20) continue;
                int action = LogAction(line);
                if ((filter > 0 && filter != action) ||
                    (!query.empty() && Blocker::Lower(line).find(query) == std::wstring::npos)) continue;
                auto exe = line.rfind(L" | exe=");
                std::wstring process = exe == std::wstring::npos ? L"" : line.substr(exe + 7);
                rows.push_back({ std::move(line), std::move(process) });
            }
            std::reverse(rows.begin(), rows.end());
            int top = ListView_GetTopIndex(list);
            int selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
            std::wstring selectedLine = selected >= 0 && static_cast<size_t>(selected) < visibleLog.size() ?
                visibleLog[selected].line : L"";
            std::map<std::wstring, SampleLabels::Sample> labelsByLine;
            SampleLabels::Load(labelsByLine);
            visibleLog = std::move(rows);
            ::SendMessageW(list, WM_SETREDRAW, FALSE, 0);
            ListView_DeleteAllItems(list);
            constexpr wchar_t const* labels[]{ L"事件", L"拦截", L"放行", L"监控", L"拦截未生效" };
            int index = 0;
            for (auto const& row : visibleLog)
            {
                auto end = row.line.rfind(L" | class=");
                auto begin = row.line.rfind(L" | title=", end);
                std::wstring title = begin == std::wstring::npos || end == std::wstring::npos ?
                    L"" : row.line.substr(begin + 9, end - begin - 9);
                auto action = LogAction(row.line);
                const wchar_t* label = labels[action];
                if (action == 1) {
                    if (row.line.find(L" | result=已关闭 |") != std::wstring::npos) label = L"已关闭";
                    else if (row.line.find(L" | result=已隐藏 |") != std::wstring::npos) label = L"已隐藏";
                }
                auto mark = labelsByLine.find(row.line);
                auto text = mark == labelsByLine.end() ? L"" : mark->second.label == L"popup" ? L"弹窗" : L"误关";
                InsertRow(list, index, { row.line.substr(0, 19), label, text, row.exe, title });
                if (row.line == selectedLine)
                    ListView_SetItemState(list, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                ++index;
            }
            RestoreScroll(list, top);
            RestoreScroll(list, top);
            ::SendMessageW(list, WM_SETREDRAW, TRUE, 0);
            ::InvalidateRect(list, nullptr, TRUE);
        }

        static int LogAction(std::wstring const& line)
        {
            if (line.compare(20, 13, L"action=failed") == 0) return 4;
            if (line.compare(20, 12, L"action=block") == 0) return 1;
            if (line.compare(20, 12, L"action=allow") == 0) return 2;
            if (line.compare(20, 14, L"action=monitor") == 0) return 3;
            return 0;
        }

        void AddLogProcessToWhitelist()
        {
            int selected = ListView_GetNextItem(Get(LogList), -1, LVNI_SELECTED);
            if (selected < 0 || visibleLog[selected].exe.empty()) { Inform(L"请先选择一条含进程名的日志。"); return; }
            Blocker::Rule rule;
            rule.isWhitelist = true;
            rule.conditions.push_back({ Blocker::RuleField::Exe, Blocker::MatchMode::Exact, visibleLog[selected].exe });
            SaveRule(std::move(rule));
        }

        void ShowLogDetails()
        {
            int selected = ListView_GetNextItem(Get(LogList), -1, LVNI_SELECTED);
            if (selected >= 0) Inform(visibleLog[selected].line);
            else Inform(L"请先选中一条日志。");
        }
    };

    LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept
    {
        auto* app = reinterpret_cast<MainWindow*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE)
        {
            auto* create = reinterpret_cast<CREATESTRUCTW const*>(lparam);
            app = static_cast<MainWindow*>(create->lpCreateParams);
            app->window = window;
            ::SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        }
        if (!app) return ::DefWindowProcW(window, message, wparam, lparam);
        if (app->ShellRestarted(message) || TrayIcon::Handle(message, wparam, lparam)) return 0;

        switch (message)
        {
        case WM_CREATE: return app->Initialize() ? 0 : -1;
        case WM_SIZE: app->Layout(); return 0;
        case WM_GETMINMAXINFO:
        {
            auto* bounds = reinterpret_cast<MINMAXINFO*>(lparam);
            bounds->ptMinTrackSize = { app->Scale(615), app->Scale(535) };
            return 0;
        }
        case WM_NOTIFY: if (app->Notify(*reinterpret_cast<NMHDR const*>(lparam))) return 0; break;
        case WM_COMMAND: if (app->Command(LOWORD(wparam), HIWORD(wparam))) return 0; break;
        case WM_TIMER: if (wparam == RefreshTimer) app->Tick(); return 0;
        case WM_CLOSE: app->Close(); return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION: if (wparam) ::DestroyWindow(window); return 0;
        case WM_DESTROY: app->Shutdown(); ::PostQuitMessage(0); return 0;
        case ShowNotification: app->NotifyBlock(); return 0;
        }
        if (message == AutoStart::RestoreMessage()) { TrayIcon::Restore(); return 0; }
        return ::DefWindowProcW(window, message, wparam, lparam);
    }

    bool LaunchedAtStartup()
    {
        int count{};
        auto args = ::CommandLineToArgvW(::GetCommandLineW(), &count);
        bool autostart = false;
        for (int i = 1; args && i < count; ++i)
            if (wcscmp(args[i], L"--autostart") == 0) autostart = true;
        if (args) ::LocalFree(args);
        return autostart;
    }

    void ActivateExistingWindow()
    {
        for (int attempt = 0; attempt < 40; ++attempt)
        {
            if (HWND existing = ::FindWindowW(WindowClass, nullptr))
            {
                DWORD process{};
                ::GetWindowThreadProcessId(existing, &process);
                ::AllowSetForegroundWindow(process);
                ::PostMessageW(existing, AutoStart::RestoreMessage(), 0, 0);
                break;
            }
            ::Sleep(50);
        }
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    if (AppUpdate::InstallationInProgress()) return 0;
    ExceptionLog::Install();
    ExceptionLog::SetStage(L"app_setup");
    bool autostart = LaunchedAtStartup();
    auto singleton = ::CreateMutexExW(nullptr, L"Local\\PopKiller.Win7.Main", 0, SYNCHRONIZE);
    if (!singleton) return 1;
    if (::GetLastError() == ERROR_ALREADY_EXISTS)
    {
        if (!autostart) ActivateExistingWindow();
        ::CloseHandle(singleton);
        return 0;
    }

    if (!UserData::Initialize()) { ::CloseHandle(singleton); return 1; }
    DailyLogs::Maintain(true);
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES };
    ::InitCommonControlsEx(&controls);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = WindowClass;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.hIcon = ::LoadIconW(instance, MAKEINTRESOURCEW(IDI_POPKILLER));
    wc.hIconSm = static_cast<HICON>(::LoadImageW(instance, MAKEINTRESOURCEW(IDI_POPKILLER), IMAGE_ICON,
        ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (!::RegisterClassExW(&wc)) { ::CloseHandle(singleton); return 1; }

    ExceptionLog::SetStage(L"window_creation");
    MainWindow app;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    HWND window = ::CreateWindowExW(WS_EX_CONTROLPARENT, WindowClass, L"PopKiller", style,
        CW_USEDEFAULT, CW_USEDEFAULT, ::MulDiv(870, WindowDpi(nullptr), 96), ::MulDiv(570, WindowDpi(nullptr), 96),
        nullptr, nullptr, instance, &app);
    if (!window) { ::CloseHandle(singleton); return 1; }
    ExceptionLog::SetStage(L"window_activation");
    AutoStart::AllowRestoreMessage(window);
    AutoStart::SyncPath();
    if (!autostart) ::ShowWindow(window, showCommand);
    ExceptionLog::SetStage(L"running");
    MSG message{};
    BOOL result;
    while ((result = ::GetMessageW(&message, nullptr, 0, 0)) > 0)
    {
        if (::IsDialogMessageW(window, &message)) continue;
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }
    ::CloseHandle(singleton);
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}
