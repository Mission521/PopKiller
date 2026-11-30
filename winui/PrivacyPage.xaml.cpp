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

PopKiller 完全在本机运行，默认不向互联网发送任何数据。

一、本地数据
为识别弹窗，运行时会读取窗口的进程名、路径、标题、类名、样式、进程签名状态与创建时间，以及弹窗与鼠标光标的相对距离，并由本机启发式与模型计算特征评分。这些信息仅写入程序所在目录的本地文件，不会自动上传：
· logs\blocklog-YYYY-MM-DD.txt —— 拦截 / 放行 / 监控日志
· logs\diagnostic-YYYY-MM-DD.log —— 未处理异常的时间、错误码和可用消息
· rules.json —— 黑名单 / 白名单与规则
· labels.json —— 日志页标注缓存
· winui.ini —— 程序设置
· StaticML —— 机器学习模型及其版本信息（含从网络更新后的模型）
机器学习推理全部在本机离线完成。
若开启“开机自启”，会在当前用户的注册表启动项（HKCU\Software\Microsoft\Windows\CurrentVersion\Run）写入一条指向本程序的记录；关闭时删除该记录。

二、网络请求
联网仅用于两处下载，均来自 raw.githubusercontent.com：①「社区规则库」开启时下载社区规则及其 SHA-256 校验文件；②打开「设置」页时检查 ML 模型更新（下载 popup_models.json），确认更新后再下载模型文件并校验 SHA-256。这些请求会向托管方暴露你的公网 IP、请求时间与 User-Agent，但不含任何本地数据。不打开设置页、不使用社区规则时，运行期间不会因此联网。

三、不收集
无遥测、统计或崩溃上报，无需账号；不读取文件内容、剪贴板、浏览历史或键盘输入。

四、你的控制
可随时在设置中关闭弹窗拦截、社区规则或开机自启，并自行删除上述本地文件。使用安装包安装时，卸载会移除程序文件、自启注册表项和上述运行期数据。异常日志与拦截日志仅保留 Windows 本地日期当天的记录；拦截日志超过约 1 MB 会自动截断。)";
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
