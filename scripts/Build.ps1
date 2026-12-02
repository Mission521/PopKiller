#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$Version,
    [string]$OutputDir,
    [string]$MSBuild,
    [string]$PythonExe,
    [string]$Iscc
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
. (Join-Path $PSScriptRoot 'BuildCommon.ps1')

function Invoke-BuildTool {
    param([string]$File, [string[]]$Arguments)

    & $File @Arguments | Out-Host
    if ($LASTEXITCODE -ne 0) {
        throw "$([IO.Path]::GetFileName($File)) 退出码为 $LASTEXITCODE。"
    }
}

function Find-MSBuild {
    param([string]$ExplicitPath)

    if ($ExplicitPath) {
        $candidates = @((Resolve-Path -LiteralPath $ExplicitPath).ProviderPath)
    } else {
        $candidates = @(
            (Get-Command MSBuild.exe -CommandType Application -ErrorAction SilentlyContinue).Source
            if (${env:ProgramFiles(x86)}) {
                $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
                if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
                    foreach ($installation in (& $vswhere -products '*' -requires Microsoft.Component.MSBuild -version '[17.12,)' -property installationPath)) {
                        Join-Path $installation 'MSBuild/Current/Bin/amd64/MSBuild.exe'
                        Join-Path $installation 'MSBuild/Current/Bin/MSBuild.exe'
                    }
                }
            }
        )
    }

    foreach ($path in $candidates | Where-Object { $_ } | Select-Object -Unique) {
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
        if ($path -notmatch '^(?<Install>.+)[\\/]MSBuild[\\/]Current[\\/]Bin[\\/](?:(?:amd64|arm64)[\\/])?MSBuild\.exe$') {
            continue
        }
        $toolsets = Join-Path $Matches.Install 'VC/Tools/MSVC'
        $hasV143 = Get-ChildItem -LiteralPath $toolsets -Directory -ErrorAction SilentlyContinue |
            Where-Object {
                $_.Name -match '^14\.[34][0-9]\.' -and
                ((Test-Path -LiteralPath (Join-Path $_.FullName 'bin/Hostx64/x64/cl.exe') -PathType Leaf) -or
                 (Test-Path -LiteralPath (Join-Path $_.FullName 'bin/Hostarm64/x64/cl.exe') -PathType Leaf))
            } | Select-Object -First 1
        if (-not $hasV143) { continue }

        $reported = & $path -nologo -version 2>$null |
            Where-Object { $_.Trim() -match '^[0-9]+\.[0-9]+(?:\.[0-9]+){0,2}$' } |
            Select-Object -Last 1
        if ($LASTEXITCODE -eq 0 -and $reported -and [version]$reported.Trim() -ge [version]'17.12') {
            return $path
        }
    }
    throw '找不到支持 .slnx 的 MSBuild 17.12+ 与 v143 x64 工具集。请在 Visual Studio Installer 中安装它们，或用 -MSBuild 指定相应实例的 MSBuild.exe。'
}

function Find-WindowsSdk {
    $registry = 'HKLM:/SOFTWARE/Microsoft/Windows Kits/Installed Roots'
    $roots = @(
        (Get-ItemProperty -LiteralPath $registry -Name KitsRoot10 -ErrorAction SilentlyContinue).KitsRoot10
        if (${env:ProgramFiles(x86)}) { Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10' }
    )
    $versions = foreach ($sdk in $roots | Where-Object { $_ } | Select-Object -Unique) {
        foreach ($directory in Get-ChildItem -LiteralPath (Join-Path $sdk 'Include') -Directory -ErrorAction SilentlyContinue) {
            $name = $directory.Name
            if ($name -match '^10\.0\.[0-9]+\.[0-9]+$' -and
                (Test-Path -LiteralPath (Join-Path $directory.FullName 'um/Windows.h') -PathType Leaf) -and
                (Test-Path -LiteralPath (Join-Path $sdk "Lib/$name/um/x64/kernel32.lib") -PathType Leaf) -and
                (Test-Path -LiteralPath (Join-Path $sdk "Lib/$name/ucrt/x64/ucrt.lib") -PathType Leaf) -and
                (Test-Path -LiteralPath (Join-Path $sdk "bin/$name/x64/rc.exe") -PathType Leaf)) {
                [version]$name
            }
        }
    }
    $selected = $versions | Sort-Object -Descending | Select-Object -First 1
    if (-not $selected) { throw '未找到包含 x64 库和资源编译器的 Windows 10/11 SDK。' }
    return $selected.ToString()
}

function Find-Python {
    param([string]$ExplicitPath)

    $lookup = 'import sys; print(sys.executable); print(".".join(map(str, sys.version_info[:3])))'
    if ($ExplicitPath) {
        $path = (Resolve-Path -LiteralPath $ExplicitPath).ProviderPath
        $settings = & $path -c $lookup 2>$null
    } else {
        $launcher = Get-Command py.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $python = Get-Command python.exe -CommandType Application -All -ErrorAction SilentlyContinue |
            Where-Object { $_.Source -notmatch '[\\/]Microsoft[\\/]WindowsApps[\\/]' } | Select-Object -First 1
        if ($python) { $settings = & $python.Source -c $lookup 2>$null }
        if ((-not $settings -or $settings.Count -ne 2 -or [version]$settings[1] -lt [version]'3.12') -and $launcher) {
            $settings = & $launcher.Source -3 -c $lookup 2>$null
        }
    }
    if (-not $settings -or $settings.Count -ne 2 -or [version]$settings[1] -lt [version]'3.12' -or
        $LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $settings[0] -PathType Leaf)) {
        throw '未找到 Python 3.12 或更新版本，请安装 Python 或用 -PythonExe 指定解释器。'
    }
    return [PSCustomObject]@{ Path = $settings[0]; Version = $settings[1] }
}

function Initialize-ModelPython {
    param($Python, [string]$CacheDir)

    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $fingerprint = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes("$($Python.Path):$($Python.Version)"))
    } finally { $sha.Dispose() }
    $envId = [BitConverter]::ToString($fingerprint, 0, 6).Replace('-', '').ToLowerInvariant()
    $venv = Join-Path $CacheDir "python-$envId"
    $venvPython = Join-Path $venv 'Scripts/python.exe'
    if (-not (Test-Path -LiteralPath $venvPython -PathType Leaf)) {
        Invoke-BuildTool $Python.Path @('-m', 'venv', $venv)
    }

    $modelVersion = '1.23.2'
    & $venvPython -c "import onnx, sys; sys.exit(onnx.__version__ != '$modelVersion')" 2>$null
    if ($LASTEXITCODE -ne 0) {
        & $venvPython -m pip --version *> $null
        if ($LASTEXITCODE -ne 0) { Invoke-BuildTool $venvPython @('-m', 'ensurepip') }
        Invoke-BuildTool $venvPython @('-m', 'pip', '--disable-pip-version-check', 'install', '--only-binary=:all:', "onnx==$modelVersion")
        Invoke-BuildTool $venvPython @('-c', "import onnx, sys; sys.exit(onnx.__version__ != '$modelVersion')")
    }
    return $venvPython
}

function Get-NotificationResource {
    param([string]$CacheDir)

    $sdkVersion = '2.4.0'
    $file = 'Microsoft.WindowsAppRuntime.Insights.Resource.dll'
    $expectedHash = '5485bbb3675830ab386b02b29c0fbe012764c4f04fb2573cac32985716589db6'
    $programFiles64 = if ($env:ProgramW6432) { $env:ProgramW6432 } else { $env:ProgramFiles }
    $installed = Join-Path $programFiles64 "WindowsApps/Microsoft.WindowsAppRuntime.2_${sdkVersion}.0_x64__8wekyb3d8bbwe/$file"
    if ((Test-Path -LiteralPath $installed -PathType Leaf -ErrorAction SilentlyContinue) -and
        (Get-FileHash -LiteralPath $installed -Algorithm SHA256 -ErrorAction SilentlyContinue).Hash -eq $expectedHash) {
        return $installed
    }

    $destination = Join-Path $CacheDir "WinAppSDK/$sdkVersion/$file"
    if ((Test-Path -LiteralPath $destination -PathType Leaf) -and
        (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -eq $expectedHash) {
        return $destination
    }

    $downloadDir = Join-Path $CacheDir ("sdk-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $downloadDir | Out-Null
    try {
        Write-Host "下载 Windows App SDK $sdkVersion 官方重分发包以提取通知资源 DLL（首次约 512 MB）。"
        $redist = Join-Path $downloadDir 'runtime.zip'
        $framework = Join-Path $downloadDir 'framework.msix'
        $temporaryDll = Join-Path $downloadDir $file
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -Uri 'https://aka.ms/windowsappsdk/2.4/2.4.0/Microsoft.WindowsAppRuntime.Redist.2.4.zip' `
            -OutFile $redist -MaximumRetryCount 2 -RetryIntervalSec 2 -TimeoutSec 300

        $archive = [IO.Compression.ZipFile]::OpenRead($redist)
        try {
            $entry = $archive.GetEntry('MSIX/win10-x64/Microsoft.WindowsAppRuntime.2.msix')
            if (-not $entry) { throw 'SDK 重分发包中找不到 x64 Framework MSIX。' }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $framework)
        } finally { $archive.Dispose() }

        $archive = [IO.Compression.ZipFile]::OpenRead($framework)
        try {
            $entry = $archive.GetEntry($file)
            if (-not $entry) { throw "SDK x64 Framework MSIX 中找不到 $file。" }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $temporaryDll)
        } finally { $archive.Dispose() }

        if ((Get-FileHash -LiteralPath $temporaryDll -Algorithm SHA256).Hash -ne $expectedHash) {
            throw "Windows App SDK $sdkVersion 的通知资源 DLL 未通过 SHA-256 校验。"
        }
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
        [IO.File]::Move($temporaryDll, $destination, $true)
        return $destination
    } finally {
        Remove-Item -LiteralPath $downloadDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

function Confirm-BuildOutput {
    param([string]$Directory, [string]$Version, [string[]]$Extras = @())

    foreach ($file in (@('winui.exe') + $Extras)) {
        $path = Join-Path $Directory $file
        if (-not (Test-Path -LiteralPath $path -PathType Leaf) -or (Get-Item -LiteralPath $path).Length -eq 0) {
            throw "缺少构建产物：$path"
        }
    }
    $exe = Join-Path $Directory 'winui.exe'
    if ([Diagnostics.FileVersionInfo]::GetVersionInfo($exe).ProductVersion -cne $Version) {
        throw "产物 $exe 的版本资源与 $Version 不一致。"
    }
}

$root = Split-Path -Parent $PSScriptRoot
$phase = '检查构建环境'
$lock = $null
$pushed = $false
try {
    if (-not $IsWindows) { throw '需在装有 Visual Studio C++ 工具链的 Windows 上运行。' }
    $Version = Resolve-PopKillerVersion -Version $Version
    if (-not $OutputDir) { $OutputDir = Join-Path $root 'dist' }
    $OutputDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)
    $MSBuild = Find-MSBuild -ExplicitPath $MSBuild
    $sdk = Find-WindowsSdk
    $python = Find-Python -ExplicitPath $PythonExe
    $Iscc = Resolve-InnoCompiler -Iscc $Iscc
    Write-Host "MSBuild $MSBuild"
    Write-Host "Windows SDK $sdk · Python $($python.Version) · Inno Setup $Iscc"

    Push-Location -LiteralPath $root
    $pushed = $true
    $cache = Join-Path $root 'x64/build-tools'
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    try {
        $lock = [IO.File]::Open((Join-Path $cache 'build.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    } catch [IO.IOException] {
        throw "无法锁定构建目录 $cache。请检查目录权限及正在运行的构建。"
    }

    $common = @('-nologo', '-m', '-p:Configuration=Release', '-p:Platform=x64',
        "-p:WindowsTargetPlatformVersion=$sdk", "-p:PopKillerVersion=$Version")
    $winUiSolution = Join-Path $root 'winui.slnx'
    $winUiOutput = Join-Path $root 'x64/Release/winui'
    $win7Output = Join-Path $root 'x64/Release/win7'

    $phase = '还原 NuGet 依赖'
    Write-Host "[$phase]"
    Invoke-BuildTool $MSBuild (@($winUiSolution, '-t:Restore', '-p:RestorePackagesConfig=true',
        "-p:RestoreRepositoryPath=$(Join-Path $root 'packages')") + $common)

    $phase = '准备 Win7 模型和 WinUI 通知资源'
    Write-Host "[$phase]"
    $modelPython = Initialize-ModelPython -Python $python -CacheDir $cache
    $insights = Get-NotificationResource -CacheDir $cache

    $phase = '编译 WinUI Release x64'
    Write-Host "[$phase]"
    Invoke-BuildTool $MSBuild (@($winUiSolution, '-t:Build',
        "-p:OutDir=$($winUiOutput.Replace('\', '/'))/",
        "-p:WinAppRuntimeInsightsDll=$insights") + $common)
    Confirm-BuildOutput $winUiOutput $Version @(
        'Assets/app.png', 'Microsoft.WindowsAppRuntime.Insights.Resource.dll')

    $phase = '编译 Win7 和更新助手 Release x64'
    Write-Host "[$phase]"
    Invoke-BuildTool $MSBuild (@((Join-Path $root 'win7/PopKiller.Win7.vcxproj'), '-t:Build',
        "-p:PythonExe=$modelPython") + $common)
    Confirm-BuildOutput $win7Output $Version @('PopKiller.Update.exe')
    $helper = Join-Path $win7Output 'PopKiller.Update.exe'
    if ([Diagnostics.FileVersionInfo]::GetVersionInfo($helper).ProductVersion -cne $Version) {
        throw "产物 $helper 的版本资源与 $Version 不一致。"
    }

    $phase = '编译统一安装包'
    Write-Host "[$phase]"
    $setup = & (Join-Path $root 'installer/New-Setup.ps1') -Version $Version -OutputDir $OutputDir `
        -AppOutput $winUiOutput -Win7AppOutput $win7Output -Iscc $Iscc
    if (-not $setup -or -not (Test-Path -LiteralPath $setup -PathType Leaf)) { throw "缺少安装包：$setup" }
    Write-Output $setup
} catch {
    throw "[$phase] $($_.Exception.Message)"
} finally {
    if ($lock) { $lock.Dispose() }
    if ($pushed) { Pop-Location }
}
