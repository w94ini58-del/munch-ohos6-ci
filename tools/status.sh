#!/bin/bash
# 把构建状态写回仓库，供任何地方用 raw 链接观测（不依赖 Actions API）。
# 用法: status.sh <BUILDING|OK|FAILED|LATEST> <详情>
# 额外：每次非 LATEST 状态追加一行到 status-log.txt（永久历史，status.txt 会被覆盖）。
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
if [ "$STATE" != LATEST ]; then
  printf '%s %s %s\n' "$TS" "$STATE" "$DETAIL" >> status-log.txt
  git add status-log.txt
fi
git commit -q -m "chore(status): $STATE" || true

BRANCH="${GITHUB_REF_NAME:-main}"
# 先直接推（正常情况就是快进）；被拒再 fetch+rebase 重试。
# 注意：rebase 失败时也必须退回“裸推送”，否则一个失败分支会让状态完全不更新。
if git push -q origin "HEAD:$BRANCH" 2>/dev/null; then exit 0; fi
for i in 1 2 3; do
  git fetch -q origin "$BRANCH" || true
  git rebase --autostash "FETCH_HEAD" >/dev/null 2>&1 || git rebase --abort >/dev/null 2>&1 || true
  if git push -q origin "HEAD:$BRANCH" 2>/dev/null; then exit 0; fi
  sleep 2
done
echo 'warn: 状态推送失败（不阻断构建）'
