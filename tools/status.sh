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
git commit -q -m "chore(status): $STATE" || exit 0
git push -q origin "HEAD:${GITHUB_REF_NAME:-main}" || echo 'warn: push 失败（不阻断构建）'
