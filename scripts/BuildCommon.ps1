function Resolve-PopKillerVersion {
    param([string]$Version)

    if ([string]::IsNullOrEmpty($Version)) {
        $versionFile = Join-Path (Split-Path -Parent $PSScriptRoot) 'VERSION'
        $Version = (Get-Content -LiteralPath $versionFile -Raw -ErrorAction Stop).Trim()
    }
    if ($Version -notmatch '^(0|[1-9][0-9]{0,4})(\.(0|[1-9][0-9]{0,4})){1,3}$' -or
        ($Version.Split('.') | Where-Object { [int]$_ -gt 65535 })) {
        throw "版本号需包含 2 至 4 个整数，每段范围为 0 至 65535，例如 0.11 或 0.11.1。收到：$Version"
    }
    return $Version
}

function Resolve-InnoCompiler {
    param([string]$Iscc)

    if ($Iscc) {
        if (-not (Test-Path -LiteralPath $Iscc -PathType Leaf)) {
            throw "找不到指定的 ISCC.exe：$Iscc"
        }
        $candidates = @((Resolve-Path -LiteralPath $Iscc).ProviderPath)
    } else {
        $candidates = @(
            (Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue).Source
            foreach ($base in @(${env:ProgramFiles(x86)}, $env:ProgramFiles, $env:LOCALAPPDATA)) {
                if (-not $base) { continue }
                if ($base -eq $env:LOCALAPPDATA) { $base = Join-Path $base 'Programs' }
                foreach ($dir in Get-ChildItem -LiteralPath $base -Directory -Filter 'Inno Setup*' -ErrorAction SilentlyContinue) {
                    $exe = Join-Path $dir.FullName 'ISCC.exe'
                    if (Test-Path -LiteralPath $exe -PathType Leaf) { $exe }
                }
            }
        )
    }

    $compilers = foreach ($path in $candidates | Where-Object { $_ } | Select-Object -Unique) {
        $info = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($path)
        $fileVersion = [version]::new($info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart)
        if ($fileVersion -ge [version]'6.5.0') {
            [PSCustomObject]@{ Path = $path; Version = $fileVersion }
        }
    }
    $best = $compilers | Sort-Object Version -Descending | Select-Object -First 1
    if (-not $best) {
        throw '未找到 Inno Setup 6.5 或更新版本的 ISCC.exe，请安装 Inno Setup 或用 -Iscc 指定路径。'
    }
    return $best.Path
}
