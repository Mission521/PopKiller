#pragma once
#include <array>
#include "HeuristicScorer.h"

namespace HeuristicML
{
    // ML 特征维度（必须与 ML/train.py 的 FEATURE_NAMES 一致）
    inline constexpr size_t kFeatureCount = 27;

    // 特征下标（顺序必须与 ML/train.py 的 FEATURE_NAMES 一致）
    enum : size_t {
        kOwner = 0,
        kToolWin = 1,
        kTopmost = 2,
        kNoActivate = 3,
        kResizable = 4,
        kHasMinMax = 5,
        kCaptionSysmenu = 6,
        kTitleEmpty = 7,
        kSmallWindow = 8,
        kLargeWindow = 9,
        kPathTemp = 10,
        kPathRoaming = 11,
        kClsHex = 12,
        kYoungProcess = 13,
        kUnsigned = 14,
        kUserIdle = 15,
        kFarFromMouse = 16,
        kTitleLen = 17,
        kTitleKwHits = 18,
        kGoodExe = 19,
        kWidgetWin = 20,
        kDialog32770 = 21,
        kExeDigitRatio = 22,
        kParentExplorer = 23,
        kParentSystem = 24,
        kParentUnknown = 25,
        kSameProcPrevFg = 26,
    };

    inline const std::vector<std::wstring> AD_KEYWORDS = {
        L"广告", L"优惠", L"促销", L"免费", L"中奖", L"礼包",
        L"热点", L"速看", L"推荐", L"清理", L"加速", L"升级", L"弹窗", L"资讯",
    };
    inline const std::vector<std::wstring> GOOD_EXES = {
        L"devenv.exe", L"code.exe", L"chrome.exe", L"msedge.exe", L"firefox.exe",
        L"windowsterminal.exe", L"explorer.exe", L"wechat.exe", L"weixin.exe",
        L"qq.exe", L"dingtalk.exe", L"tim.exe", L"notepad.exe", L"notepad++.exe",
        L"everything.exe", L"snipaste.exe", L"listary.exe",
        L"steamwebhelper.exe", L"steam.exe", L"qbittorrent.exe", L"rvrvpngui.exe",
        L"mixline.exe", L"mixline.ui.exe", L"oopz.exe", L"translucenttb.exe", L"hyp.exe",
        L"svchost.exe",
    };

    inline std::wstring Lower(std::wstring s) {
        std::transform(s.begin(), s.end(), s.begin(), ::towlower);
        return s;
    }

    inline std::wstring GetTitle(HWND hwnd) { WCHAR buf[256]{}; ::GetWindowTextW(hwnd, buf, 256); return Lower(buf); }
    inline std::wstring GetClass(HWND hwnd) { WCHAR buf[256]{}; ::GetClassNameW(hwnd, buf, 256); return Lower(buf); }
    inline std::wstring GetProcessName(HWND hwnd)
    {
        DWORD pid{};
        ::GetWindowThreadProcessId(hwnd, &pid);
        if (!pid) return {};
        HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) return {};
        WCHAR path[MAX_PATH]{};
        DWORD size = MAX_PATH;
        std::wstring name;
        if (::QueryFullProcessImageNameW(h, 0, path, &size))
        {
            std::wstring p = path;
            auto pos = p.find_last_of(L"\\/");
            name = (pos == std::wstring::npos) ? p : p.substr(pos + 1);
        }
        ::CloseHandle(h);
        return Lower(name);
    }

    inline std::array<float, kFeatureCount> ExtractFeatures(HWND hwnd, DWORD evTime, DWORD prevForegroundPid)
    {
        HeuristicScorer::Features f = HeuristicScorer::ExtractFeatures(hwnd, evTime, prevForegroundPid);
        std::wstring title = GetTitle(hwnd);
        std::wstring cls = GetClass(hwnd);
        std::wstring exe = GetProcessName(hwnd);

        std::array<float, kFeatureCount> features = { 0 };

        features[kOwner] = (f.hasOwner > 0) ? 1.0f : 0.0f;
        features[kToolWin] = (f.toolWin > 0) ? 1.0f : 0.0f;
        features[kTopmost] = (f.topmost > 0) ? 1.0f : 0.0f;
        features[kNoActivate] = (f.noActivate > 0) ? 1.0f : 0.0f;
        features[kResizable] = (f.resizable > 0) ? 1.0f : 0.0f;
        features[kHasMinMax] = (f.hasMinMax > 0) ? 1.0f : 0.0f;
        features[kCaptionSysmenu] = (f.captionSysmenu > 0) ? 1.0f : 0.0f;
        features[kTitleEmpty] = (f.titleEmpty > 0) ? 1.0f : 0.0f;

        // 尺寸用 DPI 归一的逻辑像素（二值特征，语义等价，无需重训）
        features[kSmallWindow] = (f.wDip < HeuristicScorer::kSmallW && f.hDip < HeuristicScorer::kSmallH) ? 1.0f : 0.0f;
        features[kLargeWindow] = (f.wDip > HeuristicScorer::kLargeW || f.hDip > HeuristicScorer::kLargeH) ? 1.0f : 0.0f;
        features[kPathTemp] = (f.pathTemp > 0) ? 1.0f : 0.0f;
        features[kPathRoaming] = (f.pathRoaming > 0) ? 1.0f : 0.0f;
        features[kClsHex] = (f.clsHexRatio > HeuristicScorer::kHexRatioThreshold) ? 1.0f : 0.0f;
        features[kYoungProcess] = (f.procAgeSec >= 0 && f.procAgeSec < HeuristicScorer::kYoungProcessSec) ? 1.0f : 0.0f;
        features[kUnsigned] = (!f.path.empty() && !HeuristicScorer::IsFileSignedCached(f.path)) ? 1.0f : 0.0f;

        features[kUserIdle] = f.userIdle;
        features[kFarFromMouse] = f.farFromMouse;

        features[kTitleLen] = static_cast<float>(title.size());
        float kw_hits = 0.0f;
        for (const auto& kw : AD_KEYWORDS) {
            if (title.find(kw) != std::wstring::npos) kw_hits += 1.0f;
        }
        features[kTitleKwHits] = kw_hits;
        features[kGoodExe] = (std::find(GOOD_EXES.begin(), GOOD_EXES.end(), exe) != GOOD_EXES.end()) ? 1.0f : 0.0f;
        features[kWidgetWin] = (cls.find(L"widgetwin") != std::wstring::npos) ? 1.0f : 0.0f;
        features[kDialog32770] = (cls == L"#32770") ? 1.0f : 0.0f;
        int digits = 0;
        for (wchar_t c : exe) if (c >= L'0' && c <= L'9') digits++;
        features[kExeDigitRatio] = float(digits) / float(std::max<size_t>(1, exe.size()));

        // 新增 4 维：父进程（启动者）类别 + 与刚在前台进程同进程
        features[kParentExplorer] = f.parentExplorer;
        features[kParentSystem] = f.parentSystem;
        features[kParentUnknown] = f.parentUnknown;
        features[kSameProcPrevFg] = f.sameProcAsPrevForeground;

        return features;
    }
}
