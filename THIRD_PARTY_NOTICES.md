# 第三方组件许可声明

PopKiller 以 [MIT License](LICENSE.txt) 发布。以下列出 WinUI 版、Win7 版及其构建使用的第三方组件。许可文本位于源码的 `third_party/licenses/`，统一安装包将适用的许可文件放在程序目录的 `licenses/` 下。

## WinUI 与 Win7 共用

| 组件 | 版本 | 许可 | 用途 | 许可文本 |
|---|---|---|---|---|
| [nlohmann/json](https://github.com/nlohmann/json) | 3.12.0 | MIT | JSON 解析，编入两版程序 | `NlohmannJson-LICENSE.txt` |
| Microsoft Visual C++ 运行时 | 14.x | Microsoft 可再发行组件条款 | WinUI 版随包携带运行库，Win7 版静态链接 | [Microsoft Visual C++ 再分发说明](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) |

## WinUI 版

| 组件 | 版本 | 许可 | 用途 | 许可文本 |
|---|---|---|---|---|
| [ONNX Runtime](https://github.com/microsoft/onnxruntime) | 1.29.0 | MIT | 弹窗分类模型推理 | `ONNX-Runtime-LICENSE.txt`、`ONNX-Runtime-ThirdPartyNotices.txt` |
| [Windows App SDK](https://github.com/microsoft/WindowsAppSDK) | 2.4.0 | Microsoft 软件许可条款 | WinUI 框架及自包含运行时 | `WindowsAppSDK-license.txt`、`WindowsAppSDK-NOTICE.txt` |
| Windows ML | 2.2.12 | Microsoft 软件许可条款 | 机器学习运行时及 DirectML | `WindowsML-license.txt`、`WindowsML-ThirdPartyNotices.txt` |
| [Microsoft Edge WebView2 SDK](https://developer.microsoft.com/microsoft-edge/webview2/) | 1.0.4129.50 | BSD 2-Clause | WebView2 加载器 | `WebView2-LICENSE.txt`、`WebView2-NOTICE.txt` |
| [C++/WinRT](https://github.com/microsoft/cppwinrt) | 3.0.260818.1 | MIT | WinRT 的 C++ 投影 | `CppWinRT-LICENSE.txt` |
| [Windows Implementation Library](https://github.com/microsoft/wil) | 1.0.260126.7 | MIT | Windows C++ 头文件 | `WIL-LICENSE.txt` |

Win7 版内置模型参数及推理代码，模型参数在构建时从 ONNX 文件生成。

## 构建工具

| 组件 | 版本 | 用途 | 许可文本 |
|---|---|---|---|
| Windows SDK 构建工具 / MSIX 打包工具 | 10.0.28000.2705 / 1.7.260610101 | WinUI 版构建 | 源码中的 `WindowsSDK-BuildTools-NOTICE.txt` |
| [ONNX](https://github.com/onnx/onnx) | 1.23.2 | 生成 Win7 版内置模型参数 | [ONNX 许可](https://github.com/onnx/onnx/blob/main/LICENSE) |
| [Inno Setup](https://jrsoftware.org/isinfo.php) | 6.5+ | 生成统一安装包 | [Inno Setup 许可](https://jrsoftware.org/files/is/license.txt) |
