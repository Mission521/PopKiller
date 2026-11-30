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
            (Get-Command ISCC.exe -CommandType Application -All -ErrorAction SilentlyContinue).Source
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

    $candidates = @($candidates | Where-Object { $_ } | Select-Object -Unique)
    if ($candidates.Count -eq 0) {
        throw '未找到 ISCC.exe，请安装 Inno Setup 6.5 或更新版本，或用 -Iscc 指定路径。'
    }

    $minimumVersion = [version]'6.5.0'
    # Inno Setup 6.7.1 的 ISCC.exe 文件版本为 0.0.0.0，实际版本由编译器引擎报告。
    $probeScript = @'
[Setup]
AppName=PopKiller Compiler Check
AppVersion=1.0
DefaultDirName={tmp}\PopKiller-CompilerCheck
'@
    $PSNativeCommandUseErrorActionPreference = $false
    $rejected = [System.Collections.Generic.List[string]]::new()
    $compilers = foreach ($path in $candidates) {
        try {
            $probeOutput = $probeScript | & $path '/O-' '-' 2>&1
            $exitCode = $LASTEXITCODE
        } catch {
            $rejected.Add("$path（探测无法启动：$($_.Exception.Message)）")
            continue
        }
        if ($exitCode -ne 0) {
            $rejected.Add("$path（探测失败，退出码 $exitCode）")
            continue
        }

        $engineVersion = [regex]::Match(($probeOutput -join "`n"),
            '(?m)^Compiler engine version:[^\r\n]*?\b(\d+\.\d+\.\d+(?:\.\d+)?)\b')
        $version = $null
        if (-not [version]::TryParse($engineVersion.Groups[1].Value, [ref]$version)) {
            $rejected.Add("$path（退出码 $exitCode，未报告有效的编译器引擎版本）")
            continue
        }
        if ($version -lt $minimumVersion) {
            $rejected.Add("$path（引擎版本 $version，最低要求 $minimumVersion）")
            continue
        }
        [PSCustomObject]@{ Path = $path; Version = $version }
    }
    $best = $compilers | Sort-Object Version -Descending -Stable | Select-Object -First 1
    if (-not $best) {
        throw "找不到可用的 Inno Setup $minimumVersion 或更新版本。$($rejected -join '；')"
    }
    return $best.Path
}
