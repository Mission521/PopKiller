#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$Version,
    [string]$OutputDir
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'BuildCommon.ps1')

$root = Split-Path -Parent $PSScriptRoot
$Version = Resolve-PopKillerVersion -Version $Version
if (-not $OutputDir) { $OutputDir = Join-Path $root 'x64/version' }
$OutputDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)

$gitHash = 'unknown'
$git = Get-Command git -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($git) {
    try {
        $candidate = & $git.Source -C $root rev-parse --short HEAD 2>$null
        if ($LASTEXITCODE -eq 0 -and $candidate -match '^[0-9a-f]+$') { $gitHash = $candidate }
    } catch {
        # 从不带 .git 的源码归档构建时采用默认值。
    }
}
$date = Get-Date -Format 'yyyyMMdd'
$versionParts = @($Version.Split('.') + @('0', '0'))[0..3]
$display = "Beta $Version ($date.$gitHash)"
$header = @"
#ifndef POPKILLER_VERSION_INFO_H
#define POPKILLER_VERSION_INFO_H
#define POPKILLER_VERSION_NUMBER $($versionParts -join ',')
#define POPKILLER_VERSION_TEXT "$Version"
#define APP_VERSION_STRING L"$display"
#endif
"@
$header += [Environment]::NewLine

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$path = Join-Path $OutputDir 'PopKillerVersionInfo.h'
if (-not (Test-Path -LiteralPath $path -PathType Leaf) -or
    [IO.File]::ReadAllText($path) -cne $header) {
    [IO.File]::WriteAllText($path, $header)
    Write-Host "PopKillerVersionInfo.h → $display"
}
