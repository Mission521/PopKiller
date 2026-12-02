#include "pch.h"
#include "PrivacyPage.xaml.h"
#include <PopKillerVersionInfo.h>
#if __has_include("PrivacyPage.g.cpp")
#include "PrivacyPage.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::winui::implementation
{
    PrivacyPage::PrivacyPage()
    {
        InitializeComponent();

        std::wstring text = LR"(
PopKiller 隐私声明
适用版本：)";
        text += APP_VERSION_STRING;
        text += LR"( ｜ 生效日期：2026 年 10 月 5 日

PopKiller 在本机识别弹窗。程序会联网检查更新，拦截数据留在本机。

一、本地数据
为识别弹窗，运行时会读取窗口的进程名、路径、标题、类名、样式、进程签名状态与创建时间，以及弹窗与鼠标光标的相对距离，并由本机启发式与模型计算特征评分。这些信息仅写入程序所在目录的本地文件，不会自动上传：
· logs\blocklog-YYYY-MM-DD.txt —— 拦截 / 放行 / 监控日志
· logs\diagnostic-YYYY-MM-DD.log —— 未处理异常的时间、错误码和可用消息
· rules.json —— 黑名单 / 白名单与规则
· labels.json —— 日志页标注缓存
· winui.ini —— 程序设置
· StaticML —— 机器学习模型及其版本信息（含从网络更新后的模型）
· HKCU\Software\PopKiller\Updates —— 更新偏好、最近检查时间与安装结果
· %LOCALAPPDATA%\PopKiller\Updates —— 下载和安装期间使用的缓存
机器学习推理全部在本机离线完成。
若开启“开机自启”，会在当前用户的注册表启动项（HKCU\Software\Microsoft\Windows\CurrentVersion\Run）写入一条指向本程序的记录；关闭时删除该记录。

二、网络请求
开启「社区规则库」时，以及检查、下载 ML 模型更新时，会访问 raw.githubusercontent.com。程序每天从 GitHub Releases 检查新版，用户点击安装或开启自动更新后下载并校验安装包。这些请求会向托管方发送公网 IP、请求时间和 User-Agent。本地规则、日志和设置不会随请求上传。

三、不收集
无遥测、统计或崩溃上报，无需账号；不读取文件内容、剪贴板、浏览历史或键盘输入。

四、你的控制
可随时在设置中关闭弹窗拦截、社区规则、开机自启或自动安装更新，并自行删除上述本地文件。使用安装包安装时，卸载会移除程序文件、自启注册表项和本地配置。异常日志与拦截日志保留 Windows 本地日期当天的记录，拦截日志超过约 1 MB 会自动截断。)";
        PrivacyText().Text(text);
    }

    void PrivacyPage::BackButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (Frame().CanGoBack())
        {
            Frame().GoBack();
        }
    }
}
