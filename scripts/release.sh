#!/usr/bin/env bash

set -euo pipefail

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

push_tag=false
commit_message='Update project files'
if [ "$#" -ne 0 ]; then
    if [ "$1" != -v ] || [ "$#" -gt 2 ]; then
        fail '用法：bash scripts/release.sh [-v [版本号]]'
    fi
    if [ "$#" -eq 2 ]; then
        version=$2
    else
        printf '请输入版本号（例如 0.11.1）：' >&2
        IFS= read -r version || fail '未读取到版本号。'
    fi

    version_pattern='^(0|[1-9][0-9]{0,4})(\.(0|[1-9][0-9]{0,4})){1,3}$'
    version_error='版本号需包含 2 至 4 个整数，每段范围为 0 至 65535，例如 0.11.1。'
    [[ $version =~ $version_pattern ]] || fail "$version_error"
    IFS=. read -r -a parts <<< "$version"
    for part in "${parts[@]}"; do
        [ "$part" -le 65535 ] || fail "$version_error"
    done

    push_tag=true
    tag="v$version"
    tag_ref="refs/tags/$tag"
    commit_message="Release $tag"
fi

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
branch_refspec=refs/heads/master:refs/heads/master
actions_url='https://github.com/Mission521/PopKiller/actions/workflows/build-windows.yml'

branch=$(git branch --show-current)
[ "$branch" = master ] || fail '请切换到 master 分支后发布。'
git_dir=$(git rev-parse --absolute-git-dir)
for state in MERGE_HEAD CHERRY_PICK_HEAD REVERT_HEAD rebase-apply rebase-merge sequencer; do
    if [ -e "$git_dir/$state" ]; then
        fail '请先完成或中止正在进行的 Git 操作。'
    fi
done
conflicts=$(git diff --name-only --diff-filter=U)
[ -z "$conflicts" ] || fail '工作区有未解决的冲突，请先处理冲突。'

if [ "$push_tag" = false ]; then
    command -v gh >/dev/null || fail '普通推送需要 GitHub CLI（gh）来启动 Actions。'
    gh auth status --hostname github.com || fail '请先运行 gh auth login 登录 GitHub。'
fi

git fetch --no-tags origin refs/heads/master
upstream=$(git rev-parse --verify 'FETCH_HEAD^{commit}')
head=$(git rev-parse --verify HEAD)
if git merge-base --is-ancestor "$upstream" "$head"; then
    :
else
    [ "$?" -eq 1 ] || fail '无法比较本地 master 和 origin/master。'
    if git merge-base --is-ancestor "$head" "$upstream"; then
        changes=$(git status --porcelain=v1 --untracked-files=normal)
        if [ -z "$changes" ]; then
            git merge --ff-only --no-autostash --no-overwrite-ignore "$upstream"
        else
            untracked=$(git ls-files --others --exclude-standard)
            if [ -n "$untracked" ] || ! git diff --cached --quiet -- || ! git diff --quiet "$upstream" --; then
                fail '本地 master 落后于 origin/master，且有独立的本地改动。请先处理改动并同步分支。'
            fi
            current_head=$(git rev-parse --verify HEAD)
            current_branch=$(git branch --show-current)
            [ "$current_head" = "$head" ] && [ "$current_branch" = master ] ||
                fail '同步期间本地分支发生变化，请重新检查后再试。'
            # 工作区已包含远端文件，仅推进分支和索引。
            git reset --mixed "$upstream"
        fi
    else
        [ "$?" -eq 1 ] || fail '无法比较本地 master 和 origin/master。'
        fail '本地 master 与 origin/master 已分叉。请先同步分支后再发布。'
    fi
fi

reuse_tag=false
if [ "$push_tag" = true ]; then
    if git ls-remote --exit-code --refs origin "$tag_ref" >/dev/null; then
        fail "远端标签 $tag 已存在。请在 Actions 查看对应运行，或使用新版本号。"
    else
        [ "$?" -eq 2 ] || fail "无法检查远端标签 $tag。"
    fi

    if git show-ref --verify --quiet "$tag_ref"; then
        changes=$(git status --porcelain=v1 --untracked-files=normal)
        tag_type=$(git cat-file -t "$tag_ref")
        target=$(git rev-parse --verify "$tag_ref^{commit}")
        head=$(git rev-parse HEAD)
        if [ -n "$changes" ] || [ "$tag_type" != tag ] || [ "$target" != "$head" ]; then
            fail "本地标签 $tag 已存在，无法用于当前发布。请核对标签或使用新版本号。"
        fi
        reuse_tag=true
    else
        [ "$?" -eq 1 ] || fail "无法检查本地标签 $tag。"
    fi
fi

if [ "$reuse_tag" = false ]; then
    git add -A
    if git diff --cached --quiet; then
        :
    elif [ "$?" -eq 1 ]; then
        git commit -m "$commit_message"
    else
        fail '无法检查暂存区。'
    fi
    changes=$(git status --porcelain=v1 --untracked-files=normal)
    [ -z "$changes" ] || fail '提交后工作区仍有改动，请核对后重试。'
    if [ "$push_tag" = true ]; then
        git tag -a "$tag" -m "$commit_message"
    fi
fi

if [ "$push_tag" = true ]; then
    git push --atomic --no-follow-tags origin "$branch_refspec" "$tag_ref:$tag_ref" ||
        fail "推送失败。本地提交和标签 $tag 已保留，修正原因后可用同一命令重试。"
    printf '已推送 master 和 %s。\n' "$tag"
else
    git push --no-follow-tags origin "$branch_refspec"
    printf '%s\n' '已推送 master。'
    gh workflow run build-windows.yml --repo Mission521/PopKiller --ref master ||
        fail "master 已推送。请在 Actions 确认构建是否已创建，再决定是否重试。$actions_url"
fi
printf '%s\n' "$actions_url"
