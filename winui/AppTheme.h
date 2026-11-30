#pragma once

#include <windows.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Windows.UI.h>

namespace AppTheme
{
    inline int32_t ThemeIndex{ 0 };   // 0 普通 / 1 Mica
    inline winrt::Microsoft::UI::Xaml::Controls::Panel TitleBarElement{ nullptr };

    inline void ApplyTitleBar(winrt::Microsoft::UI::Windowing::AppWindowTitleBar const& titleBar)
    {
        namespace ui = winrt::Windows::UI;
        namespace mux = winrt::Microsoft::UI::Xaml;

        bool mica = (ThemeIndex == 1);
        bool dark = TitleBarElement &&
            (TitleBarElement.ActualTheme() == mux::ElementTheme::Dark);
        auto bg = mica ? ui::Colors::Transparent()
            : (dark ? ui::Colors::Black() : ui::Colors::White());

        titleBar.BackgroundColor(bg);
        titleBar.InactiveBackgroundColor(bg);

        auto fg = dark ? ui::Colors::White() : ui::Colors::Black();
        auto inactiveFg = dark ? ui::Color{ 0xFF, 0x9E, 0x9E, 0x9E } : ui::Colors::Gray();
        auto hoverBg = dark ? ui::Color{ 0x1A, 0xFF, 0xFF, 0xFF }
        : ui::Color{ 0x14, 0x00, 0x00, 0x00 };
        auto pressedBg = dark ? ui::Color{ 0x33, 0xFF, 0xFF, 0xFF }
        : ui::Color{ 0x24, 0x00, 0x00, 0x00 };

        titleBar.ForegroundColor(fg);
        titleBar.InactiveForegroundColor(inactiveFg);
        titleBar.ButtonBackgroundColor(ui::Colors::Transparent());
        titleBar.ButtonInactiveBackgroundColor(ui::Colors::Transparent());
        titleBar.ButtonForegroundColor(fg);
        titleBar.ButtonInactiveForegroundColor(inactiveFg);
        titleBar.ButtonHoverBackgroundColor(hoverBg);
        titleBar.ButtonHoverForegroundColor(fg);
        titleBar.ButtonPressedBackgroundColor(pressedBg);
        titleBar.ButtonPressedForegroundColor(fg);

        if (TitleBarElement)
        {
            TitleBarElement.Background(mux::Media::SolidColorBrush{ bg });
        }
    }
}

namespace DarkMode
{
    enum class PreferredAppMode
    {
        Default,
        AllowDark,
        ForceDark,
        ForceLight,
        Max
    };

    using AllowDarkModeForAppFn = bool(WINAPI*)(bool);                          // ordinal 135 on Windows 10 1809
    using SetPreferredAppModeFn = PreferredAppMode(WINAPI*)(PreferredAppMode); // ordinal 135 on Windows 10 1903+
    using AllowDarkModeForWindowFn = bool(WINAPI*)(HWND, bool);                 // ordinal 133
    using FlushMenuThemesFn = void(WINAPI*)();                                // ordinal 136

    inline AllowDarkModeForWindowFn AllowDarkModeForWindow{};
    inline FlushMenuThemesFn FlushMenuThemes{};

    inline void Init()
    {
        if (AllowDarkModeForWindow) return;

        auto ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return;
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        auto rtlGetVersion = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(ntdll, "RtlGetVersion"));
        OSVERSIONINFOW version{};
        version.dwOSVersionInfoSize = sizeof(version);
        if (!rtlGetVersion || rtlGetVersion(&version) != 0 ||
            version.dwMajorVersion < 10 || version.dwBuildNumber < 17763) return;

        HMODULE ux = ::LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!ux) return;

        auto appMode = ::GetProcAddress(ux, MAKEINTRESOURCEA(135));
        auto windowMode = ::GetProcAddress(ux, MAKEINTRESOURCEA(133));
        if (!appMode || !windowMode)
        {
            ::FreeLibrary(ux);
            return;
        }

        // Windows 10 的序号 145 对应其他主题函数。窗口深色模式使用已核对的序号 133。
        AllowDarkModeForWindow = reinterpret_cast<AllowDarkModeForWindowFn>(windowMode);
        FlushMenuThemes = reinterpret_cast<FlushMenuThemesFn>(
            ::GetProcAddress(ux, MAKEINTRESOURCEA(136)));

        // 创建窗口前设置进程外观。保留模块引用以维持窗口和菜单函数的有效性。
        if (version.dwBuildNumber >= 18362)
        {
            reinterpret_cast<SetPreferredAppModeFn>(appMode)(PreferredAppMode::AllowDark);
        }
        else
        {
            reinterpret_cast<AllowDarkModeForAppFn>(appMode)(true);
        }
    }

    // 为原生窗口启用系统深色模式。
    inline void ApplyToWindow(HWND hwnd)
    {
        if (hwnd && AllowDarkModeForWindow) AllowDarkModeForWindow(hwnd, true);
    }

    // 系统主题变化时刷新已缓存的主题，使下次弹出菜单即时生效。
    inline void RefreshMenus()
    {
        if (FlushMenuThemes) FlushMenuThemes();
    }
}
