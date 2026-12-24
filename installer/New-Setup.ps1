# New-Setup.ps1 — 从已构建的 Release 输出生成 PopKiller 安装包（Inno Setup / 机器级 / 中文界面）
#
# 前置：
#   1) 已构建 WinUI、Win7 和 Win7 输出目录中的 PopKiller.Update.exe；
#   2) 已安装 Inno Setup 6.5+（含 ISCC.exe），并确保 installer\lang\ChineseSimplified.isl 存在。
#
# 用法（在仓库根或任意位置）：
#   pwsh -File installer\New-Setup.ps1
#   pwsh -File installer\New-Setup.ps1 -Version 0.11.2
#
# 说明：脚本把 VC++ 运行时（app-local）与打包所需文件放进临时舞台，排除 pdb/lib/exp 与运行期文件，
#       再调用 ISCC 编译 installer\PopKiller.iss。产物默认输出到 dist\。

[CmdletBinding()]
param(
  [string]$AppOutput,                                   # 默认 <repo>\x64\Release\winui
  [string]$OutputDir,                                   # 默认 <repo>\dist
  [string]$Version,
  [string]$SetupName,                                   # 不含扩展名的输出文件名
  [string]$Iscc,                                        # 可选：显式指定 ISCC.exe 路径
  [string]$Win7AppOutput                                # 默认 <repo>\x64\Release\win7
)

$ErrorActionPreference = "Stop"
if ($PSVersionTable.PSEdition -ne 'Core' -or $PSVersionTable.PSVersion.Major -lt 7) {
    throw "This script requires PowerShell 7 (pwsh). Run it with: pwsh -File `"$PSCommandPath`""
}

$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $root "scripts/BuildCommon.ps1")
$Version = Resolve-PopKillerVersion -Version $Version
if (-not $AppOutput) { $AppOutput = Join-Path $root "x64\Release\winui" }
if (-not $Win7AppOutput) { $Win7AppOutput = Join-Path $root "x64\Release\win7" }
if (-not $OutputDir) { $OutputDir = Join-Path $root "dist" }
$OutputDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)
if (-not $SetupName) { $SetupName = "PopKiller-$Version-x64-setup" }
$issPath = Join-Path $PSScriptRoot "PopKiller.iss"
$outExe = Join-Path $OutputDir "$SetupName.exe"

if (-not (Test-Path -LiteralPath (Join-Path $AppOutput "winui.exe") -PathType Leaf)) {
    throw "找不到 $AppOutput\winui.exe，请先构建 Release|x64。"
}
if (-not (Test-Path -LiteralPath (Join-Path $Win7AppOutput "winui.exe") -PathType Leaf)) {
    throw "找不到 $Win7AppOutput\winui.exe，请先构建 Win7 Release|x64。"
}
$helper = Join-Path $Win7AppOutput 'PopKiller.Update.exe'
if (-not (Test-Path -LiteralPath $helper -PathType Leaf) -or (Get-Item -LiteralPath $helper).Length -eq 0) {
    throw "找不到可用的 $helper，请重新构建 Win7 Release|x64。"
}
if ((Resolve-Path -LiteralPath $AppOutput).Path -eq (Resolve-Path -LiteralPath $Win7AppOutput).Path) {
    throw "WinUI 与 Win7 构建输出必须来自不同目录。"
}
if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot "lang\ChineseSimplified.isl") -PathType Leaf)) {
    throw "缺少 installer\lang\ChineseSimplified.isl（简体中文语言文件）"
}

$Iscc = Resolve-InnoCompiler -Iscc $Iscc

# 舞台（临时目录，避免污染构建输出）
$stagingRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("popkiller_setup_" + [guid]::NewGuid().ToString("N"))
$stage = Join-Path $stagingRoot "PopKiller"
$win7Stage = Join-Path $stagingRoot "PopKillerWin7"
$pendingExe = $null

try {
    New-Item -ItemType Directory -Force -Path $stage, $win7Stage | Out-Null
    Write-Host "复制输出到舞台：$stage"
    foreach ($item in Get-ChildItem -LiteralPath $AppOutput | Where-Object {
        $_.Name -notin @('logs', 'crashpad', 'crashpad_handler.exe')
    }) {
        Copy-Item -LiteralPath $item.FullName -Destination $stage -Recurse -Force
    }
    Copy-Item -LiteralPath (Join-Path $Win7AppOutput "winui.exe") -Destination $win7Stage
    Copy-Item -LiteralPath $helper -Destination $win7Stage

    $stageModels = Join-Path $stage "StaticML"
    if (-not (Test-Path -LiteralPath $stageModels)) {
        Copy-Item -LiteralPath (Join-Path $root "StaticML") -Destination $stageModels -Recurse
    }

    Write-Host "排除 pdb/lib/exp 与运行期文件"
    Get-ChildItem $stage -Recurse -File | Where-Object { $_.Extension -in @('.pdb','.lib','.exp','.dmp') } | Remove-Item -Force
    Get-ChildItem $stage -Force -File |
        Where-Object { $_.Name -in @('rules.json','rules.json.bak','labels.json','winui.ini','blocklog.txt','notifydiag.txt') -or $_.Name -like 'rules.json.corrupt-*' -or $_.Extension -eq '.log' } |
        Remove-Item -Force

    Write-Host "只保留 zh-CN/en-US 语言资源"
    Get-ChildItem $stage -Directory |
        Where-Object { $_.Name -match '^[a-z]{2}(-[A-Za-z]+)*$' -and $_.Name -notin @('zh-CN','en-US') } |
        Remove-Item -Recurse -Force

    # VC++ 运行时（app-local）
    $redists = foreach ($base in @($env:ProgramW6432, $env:ProgramFiles, ${env:ProgramFiles(x86)}) |
        Where-Object { $_ } | Select-Object -Unique) {
        Get-ChildItem (Join-Path $base 'Microsoft Visual Studio/*/*/VC/Redist/MSVC') -Directory -ErrorAction SilentlyContinue
    }
    $crt = $redists | ForEach-Object {
        Get-ChildItem -LiteralPath $_.FullName -Directory -ErrorAction SilentlyContinue
    } | Sort-Object Name -Descending | ForEach-Object {
        Get-ChildItem (Join-Path $_.FullName 'x64/Microsoft.VC*.CRT') -Directory -ErrorAction SilentlyContinue
    } | Select-Object -First 1
    if ($crt) {
        Copy-Item (Join-Path $crt.FullName '*.dll') $stage -Force
        Write-Host "已加入 VC++ 运行时：$($crt.FullName)"
    } else {
        Write-Warning "未找到 x64 VC++ CRT，目标机需自备 VC++ 运行库"
    }

    $stageOutput = Join-Path $stagingRoot "Output"
    New-Item -ItemType Directory -Force -Path $stageOutput | Out-Null
    $stageExe = Join-Path $stageOutput "$SetupName.exe"

    Write-Host "编译安装包：$outExe"
    & $Iscc "/DStageDir=$stage" "/DWin7StageDir=$win7Stage" "/DAppVer=$Version" "/DOutDir=$stageOutput" "/DSetupName=$SetupName" $issPath | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "ISCC 编译失败（exit $LASTEXITCODE）" }
    if (-not (Test-Path -LiteralPath $stageExe -PathType Leaf) -or (Get-Item -LiteralPath $stageExe).Length -eq 0) {
        throw "未生成有效的安装包：$outExe"
    }
    New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
    # 在目标目录完成复制后再替换，以便跨盘打包失败时保留上一份安装包。
    $pendingExe = Join-Path $OutputDir ("popkiller_setup_" + [guid]::NewGuid().ToString("N") + ".tmp")
    Copy-Item -LiteralPath $stageExe -Destination $pendingExe
    [IO.File]::Move($pendingExe, $outExe, $true)

    $files = (Get-ChildItem $stage, $win7Stage -Recurse -File | Measure-Object).Count
    $f = Get-Item $outExe
    Write-Host ("完成：{0}  ({1:N2} MB, {2} 个文件)" -f $f.Name, ($f.Length / 1MB), $files)
    Write-Output $outExe
}
finally {
    if ($pendingExe) { Remove-Item -LiteralPath $pendingExe -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force $stagingRoot -ErrorAction SilentlyContinue
}
