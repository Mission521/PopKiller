#Requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateNotNullOrEmpty()]
    [string]$Version,
    [switch]$IncludeAllChanges,
    [switch]$PushTag
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
. (Join-Path $PSScriptRoot 'BuildCommon.ps1')

$root = Split-Path -Parent $PSScriptRoot
if ($PushTag -and -not $Version) {
    throw '使用 -PushTag 时请提供 -Version。'
}
if ($Version) {
    $Version = Resolve-PopKillerVersion -Version $Version
}
$versionFile = Join-Path $root 'VERSION'
$branchRefspec = 'refs/heads/master:refs/heads/master'
$actionsUrl = 'https://github.com/Mission521/PopKiller/actions/workflows/build-windows.yml'

function Invoke-ReleaseGit {
    & git -C $root @args
    if ($LASTEXITCODE -ne 0) {
        throw "Git $($args[0]) 失败，退出码 $LASTEXITCODE。"
    }
}

if ((Invoke-ReleaseGit branch --show-current) -cne 'master') {
    throw '请切换到 master 分支后发布。'
}
$gitDir = Invoke-ReleaseGit rev-parse --absolute-git-dir
foreach ($state in 'MERGE_HEAD', 'CHERRY_PICK_HEAD', 'REVERT_HEAD', 'rebase-apply', 'rebase-merge', 'sequencer') {
    if (Test-Path -LiteralPath (Join-Path $gitDir $state)) {
        throw '请先完成或中止正在进行的 Git 操作。'
    }
}
if (Invoke-ReleaseGit diff --name-only --diff-filter=U) {
    throw '工作区有未解决的冲突，请先处理冲突。'
}

Invoke-ReleaseGit fetch --no-tags origin refs/heads/master
$upstream = Invoke-ReleaseGit rev-parse --verify 'FETCH_HEAD^{commit}'
$head = Invoke-ReleaseGit rev-parse --verify HEAD
& git -C $root merge-base --is-ancestor $upstream $head
if ($LASTEXITCODE -ne 0) {
    if ($LASTEXITCODE -ne 1) { throw '无法比较本地 master 和 origin/master。' }
    & git -C $root merge-base --is-ancestor $head $upstream
    if ($LASTEXITCODE -eq 1) { throw '本地 master 与 origin/master 已分叉。请先同步分支后再发布。' }
    if ($LASTEXITCODE -ne 0) { throw '无法比较本地 master 和 origin/master。' }

    $changes = Invoke-ReleaseGit status --porcelain=v1 --untracked-files=normal
    if (-not $changes) {
        Invoke-ReleaseGit merge --ff-only --no-autostash --no-overwrite-ignore $upstream
    } else {
        $untracked = Invoke-ReleaseGit ls-files --others --exclude-standard
        & git -C $root diff --cached --quiet --
        $hasStagedChanges = $LASTEXITCODE -ne 0
        & git -C $root diff --quiet $upstream --
        if ($untracked -or $hasStagedChanges -or $LASTEXITCODE -ne 0) {
            throw '本地 master 落后于 origin/master，且有独立的本地改动。请先处理改动并同步分支。'
        }
        if ((Invoke-ReleaseGit rev-parse --verify HEAD) -cne $head -or
            (Invoke-ReleaseGit branch --show-current) -cne 'master') {
            throw '同步期间本地分支发生变化，请重新检查后再试。'
        }
        # 工作区已包含远端文件，仅推进分支和索引。
        Invoke-ReleaseGit reset --mixed $upstream
    }
}

$changes = Invoke-ReleaseGit status --porcelain=v1 --untracked-files=normal
if ($changes -and -not $IncludeAllChanges) {
    throw '工作区有未提交改动。请先提交，或显式指定 -IncludeAllChanges。'
}
if (-not $PushTag) {
    if (-not (Get-Command gh -CommandType Application -ErrorAction SilentlyContinue)) {
        throw '普通推送需要 GitHub CLI（gh）来启动 Actions。'
    }
    & gh auth status --hostname github.com
    if ($LASTEXITCODE -ne 0) {
        throw '请先运行 gh auth login 登录 GitHub。'
    }
}
$currentVersion = if ($Version -and [IO.File]::Exists($versionFile)) { [IO.File]::ReadAllText($versionFile).Trim() }

$reuseTag = $false
$commitMessage = if ($Version) { "Update version to $Version" } else { 'Update project files' }
if ($PushTag) {
    $tag = "v$Version"
    $tagRef = "refs/tags/$tag"
    $commitMessage = "Release $tag"
    & git -C $root ls-remote --exit-code --refs origin $tagRef | Out-Null
    if ($LASTEXITCODE -eq 0) {
        throw "远端标签 $tag 已存在。请在 Actions 查看对应运行，或使用新版本号。"
    }
    if ($LASTEXITCODE -ne 2) {
        throw "无法检查远端标签 $tag。"
    }

    & git -C $root show-ref --verify --quiet $tagRef
    $tagStatus = $LASTEXITCODE
    if ($tagStatus -eq 0) {
        $tagType = Invoke-ReleaseGit cat-file -t $tagRef
        $target = Invoke-ReleaseGit rev-parse --verify "$tagRef^{commit}"
        $head = Invoke-ReleaseGit rev-parse HEAD
        if ($changes -or $currentVersion -cne $Version -or $tagType -cne 'tag' -or $target -cne $head) {
            throw "本地标签 $tag 已存在，无法用于当前发布。请核对标签或使用新版本号。"
        }
        $reuseTag = $true
    } elseif ($tagStatus -ne 1) {
        throw "无法检查本地标签 $tag。"
    }
}

if (-not $reuseTag) {
    if ($Version -and $currentVersion -cne $Version) {
        [IO.File]::WriteAllText($versionFile, "$Version$([char]10)")
    }
    if ($IncludeAllChanges) {
        Invoke-ReleaseGit add -A
    } elseif ($Version) {
        Invoke-ReleaseGit add -- VERSION
    }

    & git -C $root diff --cached --quiet
    if ($LASTEXITCODE -eq 1) {
        Invoke-ReleaseGit commit -m $commitMessage
    } elseif ($LASTEXITCODE -ne 0) {
        throw '无法检查暂存区。'
    }
    if (Invoke-ReleaseGit status --porcelain=v1 --untracked-files=normal) {
        throw '提交后工作区仍有改动，请核对后重试。'
    }
    if ($PushTag) {
        Invoke-ReleaseGit tag -a $tag -m $commitMessage
    }
}

if ($PushTag) {
    & git -C $root push --atomic --no-follow-tags origin $branchRefspec "$($tagRef):$tagRef"
    if ($LASTEXITCODE -ne 0) {
        throw "推送失败。本地提交和标签 $tag 已保留，修正原因后可用同一命令重试。"
    }
    Write-Host "已推送 master 和 $tag。"
} else {
    Invoke-ReleaseGit push --no-follow-tags origin $branchRefspec
    Write-Host '已推送 master。'
    & gh workflow run build-windows.yml --repo Mission521/PopKiller --ref master
    if ($LASTEXITCODE -ne 0) {
        throw "master 已推送。请在 Actions 确认构建是否已创建，再决定是否重试。$actionsUrl"
    }
}
Write-Host $actionsUrl
