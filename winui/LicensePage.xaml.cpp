#include "pch.h"
#include "LicensePage.xaml.h"
#if __has_include("LicensePage.g.cpp")
#include "LicensePage.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::winui::implementation
{
    LicensePage::LicensePage()
    {
        InitializeComponent();

        LicenseText().Text(LR"(
The MIT License (MIT)
Copyright © 2026 lmg325586
Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.)

第三方组件
- nlohmann/json（MIT）
- ONNX Runtime（MIT）
- Windows App SDK 与 Windows ML（Microsoft 软件许可条款）
- Microsoft Edge WebView2 SDK（BSD 2-Clause）
- C++/WinRT 与 Windows Implementation Library（MIT）
- Microsoft Visual C++ 运行时（Microsoft 可再发行组件条款）

完整清单见项目的 THIRD_PARTY_NOTICES.md。安装版在程序目录中提供此文件和 licenses 目录。)");
    }

    void LicensePage::BackButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (Frame().CanGoBack())
        {
            Frame().GoBack();
        }
    }
}