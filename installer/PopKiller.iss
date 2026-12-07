; PopKiller.iss —— Inno Setup 脚本（机器级安装 / 简体中文界面）
;
; 通常不直接编译本文件，而是用打包脚本生成（脚本会先用临时舞台整理文件）：
;   pwsh -File installer\New-Setup.ps1
;
; 也可单独编译（StageDir 默认指向构建输出）：
;   ISCC.exe installer\PopKiller.iss
;
; 行为对齐原 MSI：
;   * 机器级安装（需管理员），默认目录 C:\PopKiller，简体中文界面
;   * 桌面快捷方式 / 开机自启 作为可选任务
;   * 安装目录授予 Users 修改权限（程序需要写 rules.json / 日志）
;   * 覆盖升级不清理运行期数据（rules.json / winui.ini / StaticML 原样保留）
;   * 卸载清理自启项、遗留启动文件夹快捷方式与运行期文件
;   * 拦截降级安装；检测到旧 MSI 安装时提示先卸载

#ifndef StageDir
  #define StageDir "..\x64\Release\winui"
#endif
#ifndef Win7StageDir
  #define Win7StageDir "..\x64\Release\win7"
#endif
#ifndef AppVer
  #define VersionFile FileOpen(AddBackslash(SourcePath) + "..\VERSION")
  #if !VersionFile
    #error "Cannot open VERSION. Specify /DAppVer to supply the version explicitly."
  #endif
  #define AppVer FileRead(VersionFile)
  #call FileClose(VersionFile)
#endif
#ifndef OutDir
  #define OutDir "..\dist"
#endif
#ifndef SetupName
  #define SetupName "PopKiller-" + AppVer + "-x64-setup"
#endif

#define AppName "PopKiller"
#define AppPublisher "lmg325586"
#define AppExe "winui.exe"
#define RunKey "Software\Microsoft\Windows\CurrentVersion\Run"
#define UninstKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\PopKiller_is1"

[Setup]
AppId=PopKiller
AppName={#AppName}
AppVersion={#AppVer}
AppVerName={#AppName} {#AppVer}
AppPublisher={#AppPublisher}
AppPublisherURL=https://github.com/lmg325586/PopKiller
AppSupportURL=https://github.com/lmg325586/PopKiller
AppUpdatesURL=https://github.com/Mission521/PopKiller/releases
VersionInfoVersion={#AppVer}
VersionInfoProductName={#AppName}
VersionInfoCompany={#AppPublisher}
DefaultDirName=C:\PopKiller
SetupIconFile={#SourcePath}\..\winui\Assets\app.ico
DisableProgramGroupPage=yes
DefaultGroupName={#AppName}
UninstallDisplayName={#AppName}
UninstallDisplayIcon={code:ProgramDir}\{#AppExe}
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=6.1sp1
OutputDir={#OutDir}
OutputBaseFilename={#SetupName}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=no
SetupLogging=yes
CloseApplications=yes
RestartApplications=no
LicenseFile={#SourcePath}\..\LICENSE.txt
AllowNoIcons=no
DirExistsWarning=auto
UsePreviousAppDir=yes
UsePreviousTasks=yes
; 自启项按设计写 HKCU（程序自身也读写 HKCU），抑制“admin 模式使用用户区域”的构建警告
UsedUserAreasWarning=no

[Languages]
Name: "zh"; MessagesFile: "{#SourcePath}\lang\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"
Name: "autostart"; Description: "开机自动启动 PopKiller（后台静默运行）"; Flags: unchecked

[Files]
Source: "{#Win7StageDir}\{#AppExe}"; DestDir: "{code:ProgramDir}"; Flags: ignoreversion; Check: UseWin7Payload
Source: "{#Win7StageDir}\PopKiller.Update.exe"; Flags: dontcopy
Source: "{#Win7StageDir}\PopKiller.Update.exe"; DestDir: "{code:ProgramDir}"; Flags: ignoreversion
Source: "{#Win7StageDir}\PopKiller.Update.exe"; DestDir: "{app}"; DestName: "{#AppExe}"; Flags: ignoreversion; Check: UseProtectedLayout
Source: "{#StageDir}\*"; DestDir: "{code:ProgramDir}"; Excludes: "\StaticML,\StaticML\*,\logs,\logs\*,\crashpad,\crashpad\*,\crashpad_handler.exe,\PopKiller.Update.exe,\rules.json,\rules.json.bak,\rules.json.corrupt-*,\winui.ini,\labels.json,*.log,*.dmp,\blocklog.txt,\notifydiag.txt"; Flags: ignoreversion recursesubdirs createallsubdirs solidbreak; Check: UseWinUIPayload
Source: "{#StageDir}\StaticML\*"; DestDir: "{code:ProgramDir}\StaticML"; Flags: ignoreversion recursesubdirs skipifsourcedoesntexist; Check: InstallInitialModels

Source: "{#SourcePath}\..\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourcePath}\..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourcePath}\..\third_party\licenses\NlohmannJson-LICENSE.txt"; DestDir: "{code:ProgramDir}\licenses"; Flags: ignoreversion
Source: "{#SourcePath}\..\third_party\licenses\*.txt"; DestDir: "{code:ProgramDir}\licenses"; Excludes: "NlohmannJson-LICENSE.txt,WindowsSDK-BuildTools-NOTICE.txt"; Flags: ignoreversion; Check: UseWinUIPayload

[Dirs]
; 备用布局沿用旧目录的数据写入方式
Name: "{app}"; Permissions: users-modify; Check: UseLegacyLayout

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{code:ProgramDir}\{#AppExe}"; WorkingDir: "{code:ProgramDir}"
Name: "{autodesktop}\{#AppName}"; Filename: "{code:ProgramDir}\{#AppExe}"; WorkingDir: "{code:ProgramDir}"; Tasks: desktopicon

[Registry]
; 安装标记；卸载时删除整个键（顺带清理旧 MSI 留下的值）
Root: HKLM; Subkey: "Software\{#AppName}"; ValueType: string; ValueName: "Installer"; ValueData: "Inno"; Flags: uninsdeletekey

[Run]
Filename: "{code:ProgramDir}\{#AppExe}"; WorkingDir: "{code:ProgramDir}"; Description: "启动 {#AppName}"; Flags: nowait postinstall skipifsilent

[InstallDelete]
; CloseApplications 会先检查此处旧 EXE 的占用。历史转储目录继续保留。
Type: files; Name: "{app}\crashpad_handler.exe"

[UninstallDelete]
; 卸载时清理运行期文件（升级安装不会触发卸载，数据不受影响）
Type: files; Name: "{app}\rules.json"
Type: files; Name: "{app}\rules.json.bak"
Type: files; Name: "{app}\rules.json.corrupt-*"
Type: files; Name: "{app}\winui.ini"
Type: files; Name: "{app}\blocklog.txt"
Type: files; Name: "{app}\labels.json"
Type: files; Name: "{app}\crash.log"
Type: files; Name: "{app}\autostart_debug.log"
Type: files; Name: "{app}\notifydiag.txt"
Type: files; Name: "{app}\logs\blocklog-????-??-??.txt"
Type: files; Name: "{app}\logs\diagnostic-????-??-??.log"
Type: files; Name: "{app}\logs\blocklog-????-??-??.txt.tmp.*"
Type: files; Name: "{app}\logs\diagnostic-????-??-??.log.tmp.*"
Type: dirifempty; Name: "{app}\logs"
Type: filesandordirs; Name: "{app}\StaticML"

[Code]
const
  CUninstKey = '{#UninstKey}';

var
  Win7Payload, WinUIPayload, InitialModels, ManagedUpdate, ProtectedLayout, ExistingInstall: Boolean;

function WriteStartupTask(): Boolean;
begin
  Result := not ManagedUpdate and not ExistingInstall;
end;

function UseWin7Payload(): Boolean;
begin
  Result := Win7Payload;
end;

function UseWinUIPayload(): Boolean;
begin
  Result := WinUIPayload;
end;

function InstallInitialModels(): Boolean;
begin
  Result := WinUIPayload and InitialModels;
end;

function UseProtectedLayout(): Boolean;
begin
  Result := ProtectedLayout;
end;

function UseLegacyLayout(): Boolean;
begin
  Result := not ProtectedLayout;
end;

function ProgramDir(Param: String): String;
begin
  Result := ExpandConstant('{app}');
  if ProtectedLayout then
    Result := AddBackslash(Result) + 'Program';
end;

function RunLayoutHelper(Mode, Root: String): Boolean;
var
  ExitCode: Integer;
begin
  if not FileExists(ExpandConstant('{tmp}\PopKiller.Update.exe')) then
    ExtractTemporaryFile('PopKiller.Update.exe');
  ExitCode := -1;
  Result := Exec(ExpandConstant('{tmp}\PopKiller.Update.exe'), Mode + ' "' + Root + '"',
    ExpandConstant('{sys}'), SW_HIDE, ewWaitUntilTerminated, ExitCode) and (ExitCode = 0);
  Log(Mode + ' returned ' + IntToStr(ExitCode));
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ExistingLayout: String;
  StartupResult: Integer;
begin
  if CurStep = ssInstall then
  begin
    ProtectedLayout := RunLayoutHelper('--prepare-install', WizardDirValue);
    if not ProtectedLayout and RegQueryStringValue(HKLM, 'Software\{#AppName}', 'ProgramLayout', ExistingLayout) and
      (ExistingLayout = 'Program') then
      RaiseException('无法验证原安装目录的权限，已停止覆盖升级。');
    if not ProtectedLayout then
      Log('无法保护安装目录。该安装仅支持普通自启。');
    InitialModels := not DirExists(AddBackslash(ProgramDir('')) + 'StaticML');
  end;
  if CurStep = ssPostInstall then
  begin
    if ProtectedLayout then
    begin
      if not RunLayoutHelper('--seal-install', ExpandConstant('{app}')) then
        RaiseException('无法保护新版程序文件，已停止安装。');
      if not RegWriteStringValue(HKLM, 'Software\{#AppName}', 'ProgramLayout', 'Program') then
        RaiseException('无法保存程序安装位置。');
    end;
    if WriteStartupTask() and WizardIsTaskSelected('autostart') then
      if not ExecAsOriginalUser(AddBackslash(ProgramDir('')) + 'PopKiller.Update.exe',
        '--ordinary-autostart', ProgramDir(''), SW_HIDE, ewWaitUntilTerminated, StartupResult) or
        (StartupResult <> 0) then
        SuppressibleMsgBox('未能为当前账户启用普通自启，可在应用设置中开启。', mbInformation, MB_OK, IDOK);
  end;
end;

function VerPart(const s: String; idx: Integer): Integer;
var
  i, part, v: Integer;
begin
  v := 0;
  part := 0;
  for i := 1 to Length(s) do
  begin
    if s[i] = '.' then
    begin
      Inc(part);
      if part > idx then Break;
    end
    else if (s[i] >= '0') and (s[i] <= '9') then
    begin
      if part = idx then v := v * 10 + (Ord(s[i]) - Ord('0'));
    end;
  end;
  Result := v;
end;

function CompareVer(const a, b: String): Integer;
var
  i, x, y: Integer;
begin
  for i := 0 to 3 do
  begin
    x := VerPart(a, i);
    y := VerPart(b, i);
    if x > y then begin Result := 1; Exit; end;
    if x < y then begin Result := -1; Exit; end;
  end;
  Result := 0;
end;

function InitializeSetup(): Boolean;
var
  cur, dummy: String;
  Version: TWindowsVersion;
  i: Integer;
begin
  for i := 1 to ParamCount do
    if CompareText(ParamStr(i), '/POPKILLERUPDATE') = 0 then
      ManagedUpdate := True;

  GetWindowsVersionEx(Version);
  Win7Payload := (Version.Major = 6) and (Version.Minor = 1) and
    (Version.ServicePackMajor >= 1) and (Version.ProductType = VER_NT_WORKSTATION);
  WinUIPayload := (Version.Major > 10) or ((Version.Major = 10) and
    ((Version.Minor > 0) or (Version.Build >= 17763)));
  Result := Win7Payload or WinUIPayload;
  if not Result then
  begin
    SuppressibleMsgBox('PopKiller 需要 Windows 7 SP1 64 位、Windows 10 1809 及以上版本或 Windows 11。',
      mbError, MB_OK, IDOK);
    Exit;
  end;

  { 旧版本由 MSI 安装时（会写 HKMU\Software\PopKiller 标记）→ 必须先卸载 }
  if RegQueryStringValue(HKLM, 'Software\{#AppName}', 'Acl', dummy) or
     RegQueryStringValue(HKLM, 'Software\{#AppName}', 'StartMenu', dummy) then
  begin
    SuppressibleMsgBox('检测到通过 MSI 安装的 PopKiller。' + #13#10#13#10 +
      '请先在“设置 → 应用”中卸载旧版，再运行本安装包。' + #13#10 +
      '注意：MSI 卸载会清理规则/配置/模型，卸载前请备份 rules.json、winui.ini 与 StaticML 文件夹。',
      mbError, MB_OK, IDOK);
    Result := False;
    Exit;
  end;

  { 降级保护 }
  if RegQueryStringValue(HKLM, CUninstKey, 'DisplayVersion', cur) then
  begin
    if CompareVer('{#AppVer}', cur) < 0 then
    begin
      SuppressibleMsgBox('已安装更高版本的 PopKiller（' + cur + '）。' + #13#10 +
        '如确需降级，请先卸载当前版本。', mbError, MB_OK, IDOK);
      Result := False;
    end;
  end;
end;

procedure RegisterExtraCloseApplicationsResources();
begin
#if Ver < EncodeVer(7, 0, 0)
  RegisterExtraCloseApplicationsResource(Is64BitInstallMode, ExpandConstant('{app}\Program\{#AppExe}'));
  RegisterExtraCloseApplicationsResource(Is64BitInstallMode, ExpandConstant('{app}\{#AppExe}'));
#else
  RegisterExtraCloseApplicationsResource(ExpandConstant('{app}\Program\{#AppExe}'));
  RegisterExtraCloseApplicationsResource(ExpandConstant('{app}\{#AppExe}'));
#endif
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  marker, location, installedVersion, target: String;
  Registered, SameDirectory, HasPreviousData: Boolean;
begin
  Result := '';
  Registered := RegQueryStringValue(HKLM, CUninstKey, 'InstallLocation', location) and
    (location <> '');
  ExistingInstall := Registered;
  SameDirectory := False;
  HasPreviousData := False;
  if Registered then
  begin
    location := RemoveBackslashUnlessRoot(ExpandFileName(location));
    target := RemoveBackslashUnlessRoot(ExpandFileName(WizardDirValue));
    SameDirectory := CompareText(target, location) = 0;
    HasPreviousData := FileExists(AddBackslash(location) + '{#AppExe}') or
      FileExists(AddBackslash(location) + 'rules.json') or
      FileExists(AddBackslash(location) + 'rules.json.bak') or
      FileExists(AddBackslash(location) + 'winui.ini') or
      FileExists(AddBackslash(location) + 'labels.json');
  end;

  if HasPreviousData and not SameDirectory then
  begin
    Result := '请在原安装目录覆盖升级，以保留规则和设置：' + #13#10 + location;
    Log(Result);
    Exit;
  end;

  if ManagedUpdate and
    (not Registered or not SameDirectory or
     not RegQueryStringValue(HKLM, 'Software\{#AppName}', 'Installer', marker) or (marker <> 'Inno') or
     not RegQueryStringValue(HKLM, CUninstKey, 'DisplayVersion', installedVersion) or
     (CompareVer('{#AppVer}', installedVersion) <= 0) or
     not FileExists(AddBackslash(location) + '{#AppExe}')) then
    Result := '现有 PopKiller 安装已变更，未执行自动覆盖升级。';
end;

procedure DeleteLegacyStartupShortcuts();
begin
  DeleteFile(ExpandConstant('{userappdata}\Microsoft\Windows\Start Menu\Programs\Startup\PopKiller.lnk'));
  DeleteFile(ExpandConstant('{commonappdata}\Microsoft\Windows\Start Menu\Programs\Startup\PopKiller.lnk'));
end;

procedure DeleteMenuShortcuts();
begin
  { Inno 建的是 PopKiller.lnk；旧 MSI 建的是「PopKiller」文件夹，两种都清 }
  DeleteFile(ExpandConstant('{commonprograms}\PopKiller.lnk'));
  DeleteFile(ExpandConstant('{userprograms}\PopKiller.lnk'));
  DelTree(ExpandConstant('{commonprograms}\PopKiller'), True, True, True);
  DelTree(ExpandConstant('{userprograms}\PopKiller'), True, True, True);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Layout: String;
  ExitCode: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    if RegQueryStringValue(HKLM, 'Software\{#AppName}', 'ProgramLayout', Layout) and (Layout = 'Program') then
      if not Exec(ExpandConstant('{app}\Program\PopKiller.Update.exe'), '--remove-autostart',
        ExpandConstant('{app}\Program'), SW_HIDE, ewWaitUntilTerminated, ExitCode) or (ExitCode <> 0) then
        RaiseException('无法清理 PopKiller 管理员自启任务。请确认任务计划程序服务正在运行后重试。');
  end;
  if CurUninstallStep = usPostUninstall then
  begin
    { 自启项可能由程序自己写入（未勾选安装任务），这里无条件清理 }
    RegDeleteValue(HKCU, '{#RunKey}', '{#AppName}');
    RegDeleteValue(HKLM, '{#RunKey}', '{#AppName}');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\{#AppName}\Updates');
    DeleteLegacyStartupShortcuts();
    DeleteMenuShortcuts();
  end;
end;
