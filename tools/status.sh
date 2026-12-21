#!/bin/bash
# 把构建状态写回仓库，供任何地方用 raw 链接观测（不依赖 Actions API）。
# 用法: status.sh <BUILDING|OK|FAILED|LATEST> <详情>
set -e
STATE=${1:?state}
DETAIL=${2:-}
cd "$(git rev-parse --show-toplevel)"
TS=$(date -u +%Y-%m-%dT%H:%M:%SZ)
if [ "$STATE" = LATEST ]; then
  OUT=latest.txt
else
  OUT=status.txt
fi
printf '%s\n%s\n%s\n' "$STATE" "$TS" "$DETAIL" > "$OUT"
git config user.name  'routeb-bot'
git config user.email 'routeb-bot@users.noreply.github.com'
git add "$OUT"
git commit -q -m "chore(status): $STATE" || true
# 关键：外部（人/脚本）可能在 run 期间推过其他提交，直接用 HEAD:main 会被拒（non-fast-forward），
# 造成 status.txt 卡在旧状态（2026-12-21 已踩：S5 失败但 status 还停在 STEP4）。
for i in 1 2 3; do
  git fetch -q origin "${GITHUB_REF_NAME:-main}" || true
  if git rebase -q --autostash "FETCH_HEAD" >/dev/null 2>&1; then
    git push -q origin "HEAD:${GITHUB_REF_NAME:-main}" && exit 0
  fi
  sleep 2
done
echo 'warn: 状态推送失败（不阻断构建）'
