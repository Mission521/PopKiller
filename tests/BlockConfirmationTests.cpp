// Windows console test. Build with POPKILLER_WIN7 and the generated Win7 model header.
#include "PopupBlocker.h"
#include "WindowPicker.h"
#include <sddl.h>
#include <stdexcept>
#include <iostream>

namespace B = PopupBlocker;
namespace D = PopupBlocker::detail;

namespace {
    enum class Behaviour { Close, Hide, ReappearOnce, StayVisible };
    struct Fixture {
        Behaviour behaviour;
        unsigned closeRequests{};
    };

    void Require(bool condition, char const* message) {
        if (!condition) throw std::runtime_error(message);
    }

    LRESULT CALLBACK FixtureProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto fixture = reinterpret_cast<Fixture*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (fixture && msg == WM_WINDOWPOSCHANGING && fixture->behaviour == Behaviour::StayVisible)
            reinterpret_cast<WINDOWPOS*>(lp)->flags &= ~SWP_HIDEWINDOW;
        if (fixture && msg == WM_CLOSE) {
            ++fixture->closeRequests;
            if (fixture->behaviour == Behaviour::Close) DestroyWindow(hwnd);
            if (fixture->behaviour == Behaviour::ReappearOnce && fixture->closeRequests == 1)
                ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND Open(Fixture& fixture, const wchar_t* title) {
        auto hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"PopKillerFixture", title, WS_POPUP | WS_VISIBLE,
            10, 10, 100, 60, nullptr, nullptr, GetModuleHandleW(nullptr), &fixture);
        Require(hwnd != nullptr, "create test window");
        return hwnd;
    }

    void Pump() {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_TIMER && D::VerificationTimer && msg.wParam == D::VerificationTimer)
                D::CheckPendingBlocks();
            else DispatchMessageW(&msg);
        }
    }

    void TestPickerDelivery() {
        namespace P = WindowPicker::detail;
        Fixture fixture{ Behaviour::Hide };
        auto hwnd = Open(fixture, L"picker");
        Require(!P::IsPickerTarget(hwnd, POINT{ 20, 20 }), "picker must skip its own windows");
        P::EnsureFrame();
        Require(P::FrameHwnd != nullptr, "picker dispatch window");
        int callbacks = 0;
        bool valid = false;
        auto queue = [&] {
            P::OnPicked = [&](WindowPicker::PickResult result) {
                ++callbacks;
                valid = result.hwnd == hwnd && !result.judgement.empty();
            };
            P::TargetHwnd = hwnd;
            P::Finish(true);
        };
        queue();
        Require(callbacks == 0, "picker invoked UI inside hook");
        Pump();
        Require(callbacks == 1 && valid, "picker did not deliver score");
        queue();
        WindowPicker::Cancel();
        Pump();
        Require(callbacks == 1, "cancelled picker delivered result");
        queue();
        DestroyWindow(hwnd);
        Pump();
        Require(callbacks == 2 && !valid, "destroyed target must not populate a rule");
    }

    void WaitForConfirmation() {
        auto until = GetTickCount64() + 5000;
        while (!D::PendingBlocks.empty() && GetTickCount64() < until) {
            Pump();
            Sleep(5);
        }
        Require(D::PendingBlocks.empty() && !D::VerificationTimer, "verification timed out");
    }

    void SetRules(bool whitelist) {
        B::Rule rule;
        rule.conditions.push_back({ B::RuleField::Title, B::MatchMode::Exact, L"target" });
        std::vector<B::Rule> rules{ rule };
        if (whitelist) {
            rule.isWhitelist = true;
            rules.push_back(rule);
        }
        B::RulesIndexView = B::BuildRuleIndex(rules);
    }

    void ShowEvent(HWND hwnd, DWORD ev = EVENT_OBJECT_SHOW) {
        B::WinEventProc(nullptr, ev, hwnd, OBJID_WINDOW, CHILDID_SELF, 0, GetTickCount());
    }

    enum class Change { None, Whitelist, Pause };
    void TestWindow(Behaviour behaviour, Change change = Change::None) {
        SetRules(false);
        B::LogBuffer.clear();
        Fixture target{ behaviour }, sibling{ Behaviour::Close };
        auto hwnd = Open(target, L"Target");
        auto other = Open(sibling, L"Other");
        std::vector<B::BlockEffect> effects;
        B::BlockOccurredCallback = [&](auto const& exe, auto const& title, int match, B::BlockEffect effect) {
            Require(!exe.empty() && title == L"target" && match == B::kFlagBlack, "original window metadata");
            effects.push_back(effect);
        };
        ShowEvent(other);
        ShowEvent(hwnd);
        Require(D::PendingBlocks.size() == 1 && effects.empty() && B::LogBuffer.empty(), "premature or missing block");
        ShowEvent(hwnd, EVENT_SYSTEM_FOREGROUND);
        if (change == Change::Whitelist) SetRules(true);
        if (change == Change::Pause) B::Paused = true;
        WaitForConfirmation();
        Require(IsWindowVisible(other) && sibling.closeRequests == 0, "unmatched sibling affected");
        if (change != Change::None || behaviour == Behaviour::StayVisible) {
            Require(IsWindowVisible(hwnd) && effects.empty(), "incorrect success");
            Require(target.closeRequests == (change == Change::None ? 2u : 1u), "retry limit or cancellation");
            if (change == Change::None)
                Require(B::LogBuffer.find("action=failed") != std::string::npos &&
                    B::LogBuffer.find(" | retries=1") != std::string::npos, "missing failure details");
        } else {
            bool closed = behaviour == Behaviour::Close;
            Require(!!IsWindow(hwnd) != closed && !IsWindowVisible(hwnd), "unexpected final window state");
            Require(effects.size() == 1 && effects[0] == (closed ? B::BlockEffect::Closed : B::BlockEffect::Hidden),
                "incorrect confirmed effect");
            Require(target.closeRequests == (behaviour == Behaviour::ReappearOnce ? 2u : 1u), "incorrect attempt count");
            Require(B::LogBuffer.find("action=block") != std::string::npos &&
                B::LogBuffer.find(" | class=popkillerfixture | exe=") != std::string::npos, "missing success metadata");
        }
        B::Paused = false;
        B::BlockOccurredCallback = nullptr;
        if (IsWindow(hwnd)) DestroyWindow(hwnd);
        DestroyWindow(other);
    }

    // The parent sets integrity before the child initializes User32.
    int DeniedChild(HWND hwnd) {
        SetLastError(ERROR_SUCCESS);
        if (PostMessageW(hwnd, WM_CLOSE, 0, 0) || GetLastError() != ERROR_ACCESS_DENIED) return 10;

        B::Rule rule;
        rule.conditions.push_back({ B::RuleField::Class, B::MatchMode::Exact, L"popkillerfixture" });
        B::RulesIndexView = B::BuildRuleIndex({ rule });
        unsigned notifications = 0;
        B::BlockOccurredCallback = [&](auto const&, auto const&, int, B::BlockEffect) { ++notifications; };
        ShowEvent(hwnd);
        if (D::PendingBlocks.size() != 1) return 11;
        WaitForConfirmation();
        if (notifications || !IsWindowVisible(hwnd)) return 12;
        if (B::LogBuffer.find("action=failed") == std::string::npos) return 13;
        if (B::LogBuffer.find(" | close_error=5") == std::string::npos) return 14;
        if (B::LogBuffer.find(" | retries=0") == std::string::npos) return 15;
        return 0;
    }

    bool LowerIntegrity(HANDLE process) {
        HANDLE token{};
        if (!OpenProcessToken(process, TOKEN_ADJUST_DEFAULT, &token)) return false;
        PSID sid{};
        bool lowered = false;
        if (ConvertStringSidToSidW(L"S-1-16-4096", &sid)) {
            TOKEN_MANDATORY_LABEL label{{ sid, SE_GROUP_INTEGRITY }};
            lowered = SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(sid)) != FALSE;
            LocalFree(sid);
        }
        CloseHandle(token);
        return lowered;
    }

    void TestDenied() {
        Fixture target{ Behaviour::StayVisible };
        auto hwnd = Open(target, L"Target");
        wchar_t exe[MAX_PATH]{};
        Require(GetModuleFileNameW(nullptr, exe, MAX_PATH) != 0, "test executable path");
        std::wstring cmd = L"\"" + std::wstring(exe) + L"\" " + std::to_wstring(reinterpret_cast<UINT_PTR>(hwnd));
        STARTUPINFOW startup{ sizeof(startup) };
        PROCESS_INFORMATION child{};
        Require(CreateProcessW(exe, cmd.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED,
            nullptr, nullptr, &startup, &child), "start low integrity test");
        if (!LowerIntegrity(child.hProcess) || ResumeThread(child.hThread) == DWORD(-1)) {
            TerminateProcess(child.hProcess, 1);
            CloseHandle(child.hThread);
            CloseHandle(child.hProcess);
            throw std::runtime_error("initialize low integrity child");
        }
        CloseHandle(child.hThread);
        auto until = GetTickCount64() + 10000;
        DWORD wait{};
        while ((wait = WaitForSingleObject(child.hProcess, 5)) == WAIT_TIMEOUT && GetTickCount64() < until) {
            Pump();
            if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        }
        if (wait != WAIT_OBJECT_0) {
            TerminateProcess(child.hProcess, 1);
            CloseHandle(child.hProcess);
            throw std::runtime_error("low integrity child timed out");
        }
        DWORD status{};
        bool exited = GetExitCodeProcess(child.hProcess, &status) != FALSE;
        CloseHandle(child.hProcess);
        if (!exited || status != 0)
            throw std::runtime_error("low integrity child failed with status " + std::to_string(status));
        Require(target.closeRequests == 0, "denied close was delivered");
        DestroyWindow(hwnd);
    }
}

int wmain(int argc, wchar_t** argv) {
    try {
        B::Running = true;
        if (argc == 2) return DeniedChild(reinterpret_cast<HWND>(std::stoull(argv[1])));
        WNDCLASSW cls{};
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpfnWndProc = FixtureProc;
        cls.lpszClassName = L"PopKillerFixture";
        Require(RegisterClassW(&cls) != 0, "register test window");
        TestPickerDelivery();
        TestWindow(Behaviour::Close);
        TestWindow(Behaviour::Hide);
        TestWindow(Behaviour::ReappearOnce);
        TestWindow(Behaviour::StayVisible);
        TestWindow(Behaviour::StayVisible, Change::Whitelist);
        TestWindow(Behaviour::StayVisible, Change::Pause);
        TestDenied();
        std::cout << "Block confirmation and UIPI tests passed\n";
        return 0;
    } catch (std::exception const& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
