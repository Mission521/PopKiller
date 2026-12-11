# installer/

生成 PopKiller 的安装包。**当前使用 Inno Setup**（`PopKiller.iss` + `New-Setup.ps1`）；旧的 WiX MSI 脚本仍保留在目录里，但不再用于发布。

## Windows 本地一键构建

构建机需要 PowerShell 7、Visual Studio 或 Build Tools（MSBuild 17.12 及以上、v143 C++ x64 工具集、Windows 10/11 SDK）、Python 3.12 及以上和 Inno Setup 6.5 及以上。

```powershell
pwsh -File scripts\Build.ps1
pwsh -File scripts\Build.ps1 -Version 0.11.2 -OutputDir 'D:\Build Output'
```

使用脚本的完整路径即可从其他目录运行。可用 `-MSBuild`、`-PythonExe` 或 `-Iscc` 指定工具路径。默认版本取自 `VERSION`，统一安装包输出到 `dist\PopKiller-<版本>-x64-setup.exe`。

脚本将 WinUI NuGet 依赖还原到 `packages\`，为 Win7 模型生成准备独立的 Python 环境，并编译两个 Release x64 项目。WinUI 通知资源 DLL 优先取自本机 Windows App SDK 2.4.0。缺少匹配文件时，首次构建会下载微软的重分发包（约 512 MB），此后复用提取的资源。

## GitHub Actions

普通推送脚本成功推送 `master` 后会启动一次构建。直接使用 `git push origin master` 后，可在 **Actions → Build Windows installer → Run workflow** 手动启动并指定版本。安装包可在运行详情的 **Artifacts** 下载。

手动构建 `codex/verify-*` 临时分支时，安装包上传成功后会自动清理仍指向该次构建提交的分支。构建或上传失败、分支已有新提交时会保留分支。清理后的产物仍可从原来的 Actions 运行下载。

### 发布预发行版

将 `v0.11.2` 这类版本标签推送到 `Mission521/PopKiller`。构建成功后，GitHub Actions 会公开标题为 `PopKiller 0.11.2` 的预发行版，并附上 `PopKiller-0.11.2-x64-setup.exe`。[Releases](https://github.com/Mission521/PopKiller/releases)

运行前确认 `origin` 指向 `Mission521/PopKiller`。普通推送需要 GitHub CLI，并通过 `gh auth login` 登录有权启动工作流的账号。指定发布参数后，脚本会原子推送分支和本次附注标签，标签触发构建与发布。推送后可在 Actions 查看进度。

Windows 使用 PowerShell 7，默认要求工作区干净。可用 `-Version` 更新并提交 `VERSION`，用 `-IncludeAllChanges` 一并提交其他已暂存、未暂存和未忽略的 Git 改动。使用 `-PushTag` 发布时必须提供 `-Version`。

```powershell
pwsh -File scripts/Publish-Release.ps1 -IncludeAllChanges
pwsh -File scripts/Publish-Release.ps1 -Version 0.11.2
pwsh -File scripts/Publish-Release.ps1 -PushTag -Version 0.11.2
```

macOS 使用系统 Bash 和 Git。脚本提交所有非忽略改动。`-v` 用于发布，可以直接传入版本号，或在脚本提示时输入。`VERSION` 可由维护者在运行前自行修改。

```bash
bash scripts/release.sh
bash scripts/release.sh -v 0.11.2
bash scripts/release.sh -v
```

## 使用已有构建打包

```powershell
pwsh -File installer\New-Setup.ps1
```

默认读取 `x64\Release\winui\winui.exe` 与 `x64\Release\win7\` 中的 `winui.exe` 和 `PopKiller.Update.exe`。可用 `-AppOutput`、`-Win7AppOutput`、`-OutputDir`、`-Version`、`-SetupName` 和 `-Iscc` 覆盖默认值。打包脚本过滤运行期和调试文件，补入 WinUI 运行时文件及默认模型，并在新包编译成功后替换输出目录里的同名安装包。

## 生成的安装包特性

- **机器级安装**（`PrivilegesRequired=admin`，需 UAC 提权）；默认目录 `C:\PopKiller`（可改）。
- **按系统安装**。Windows 7 SP1 x64 安装 Win32 版，Windows 10 1809 及以上、Windows 11 安装 WinUI 版。其他旧版系统和 32 位 Windows 会在复制文件前退出。
- **简体中文界面**（`installer/lang/ChineseSimplified.isl`）。
- **附加任务**：创建桌面快捷方式（默认勾选）、开机自动启动（默认不勾选，写 `HKCU\…\Run\PopKiller`）。
- 开始菜单快捷方式固定创建。设置页可切换普通自启和管理员自启，启用管理员自启时需要当前账户授权。360 安全卫士可能拦截任务注册并返回 `0x80004005`，可查看同一时间的防护拦截记录。卸载时仅清理 PopKiller 管理的任务，手动任务由用户管理。
- 安装器在原目录的 `Program` 子目录保护程序文件。首次运行按账户迁移规则、设置、标注和日志到 `%LOCALAPPDATA%\PopKiller\data`，并保留迁移源。使用备用布局的安装可配置普通自启。
- WinUI 版随包携带 **VC++ 运行时**（app-local），Win7 版使用静态链接。
- **升级**。直接运行新版安装包，安装器校验现有安装目录。手动安装与程序内更新都在原目录覆盖，保留 `rules.json`、`winui.ini`、`labels.json`、已有 `StaticML\` 和历史转储。升级移除旧异常处理程序，首次启动时迁移当天的文本日志。`UsePreviousAppDir` 和 `UsePreviousTasks` 会记住上次的目录与任务勾选。直接编译 Inno 脚本时也会排除用户规则、设置及标注。
- **程序内更新**。WinUI 在设置页提供更新功能，Win7 在独立的「更新」页提供。两版共用静态链接的更新助手。程序校验发布附件的大小、SHA-256 和 EXE 版本，随后由助手请求提权并静默覆盖原安装。此模式保留当前用户的自启设置和手动计划任务。Win7 使用系统 TLS 1.2 和受信根证书连接 GitHub，也可从「打开发布页」手动下载。程序在更新页面显示 UAC 取消、安装失败和需要重启等结果。
- **降级保护**：`[Code] InitializeSetup` 读取卸载项 `PopKiller_is1` 的 `DisplayVersion`，比当前包新时提示并中止。
- **旧 MSI 检测**：发现 `HKLM\Software\PopKiller` 标记（MSI 安装遗留）时提示先卸载旧 MSI。
- **卸载清理**。已迁移到用户数据目录的配置可供重装使用。
  - `[UninstallDelete]` 删除程序的规则、设置、标注、模型和文本日志，包括 `logs\` 下的拦截日志和异常日志；
  - `CurUninstallStepChanged` 删除 `HKCU`/`HKLM` 的 `…\Run\PopKiller` 值、遗留启动文件夹快捷方式（`PopKiller.lnk`），并随 `Software\PopKiller` 键一起清理。

## 发布前验证

在 Developer PowerShell 中可重跑双模型的标签对照：

```powershell
python -m pip install onnx onnxruntime==1.29.0
python win7\TestModels.py
```

用同一份安装 EXE 在干净的 Windows 7 SP1 x64、Windows 10 1809 x64 和 Windows 11 x64 上验证安装、离线启动、标题栏及任务栏图标、开机自启、覆盖升级保留数据和卸载。用无 SP1 的 Win7、32 位系统和 Windows 8.1 验证安装被拒绝。Win7 另验证组合规则、白名单优先级、窗口拾取、启发式、游戏模式、托盘气泡和日志，以及 HTTPS 成功、离线和校验失败时的社区规则行为。

程序更新的版本选择可在 Developer PowerShell 中测试。给测试程序传入 GitHub Releases API 返回的 JSON 文件，可额外核对实际发布数据。

```powershell
cl /nologo /std:c++17 /EHsc tests\UpdateMetadataTests.cpp /Fe:$env:TEMP\PopKiller.UpdateMetadataTests.exe /Fo:$env:TEMP\PopKiller.UpdateMetadataTests.obj
& "$env:TEMP\PopKiller.UpdateMetadataTests.exe"
```

发布前，用两版测试安装包验证手动更新和托盘自动更新。检查前台时自动安装会延后，以及离线、校验失败和取消 UAC 时仍可使用当前安装。覆盖后核对安装目录、规则、设置、日志、模型和开机自启状态。

## 从 MSI 迁移到 Inno Setup

1. **先备份**安装目录（默认 `C:\PopKiller`）里的 `rules.json`、`winui.ini`、`labels.json` 与 `StaticML\` 文件夹；
2. 在「设置 → 应用 → 已安装的应用」中卸载 PopKiller（MSI 卸载会清理运行期数据）；
3. 运行新的 `PopKiller-<版本>-x64-setup.exe`；
4. 启动新版后退出程序，将备份的规则、设置和标注放入 `%LOCALAPPDATA%\PopKiller\data`，再重新启动。受保护目录里的模型通过新版提供的模型更新入口更新。

## 旧 MSI（已弃用）

`New-Msi.ps1` + `CleanupCA/` 为 WiX v5 方案，保留仅作参考：`pwsh -File installer\New-Msi.ps1`（需 `dotnet tool install --global wix --version 5.0.2`）。
