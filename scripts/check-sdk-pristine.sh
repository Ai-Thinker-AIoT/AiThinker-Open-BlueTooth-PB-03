#!/usr/bin/env sh
# 校验 SDK 核心目录（components/、lib/、misc/）相对上游基线标签未被修改。
#
# 用法:
#   ./scripts/check-sdk-pristine.sh [基线标签]
# 默认基线标签: sdk-v3.1.5-upstream

set -u

BASE="${1:-sdk-v3.1.5-upstream}"
TARGET="${2:-HEAD}"

if ! git rev-parse --verify --quiet "$BASE" >/dev/null; then
    echo "[错误] 找不到基线标签: $BASE" >&2
    exit 2
fi

if git diff --quiet "$BASE" "$TARGET" -- components lib misc; then
    echo "[OK] components/、lib/ 与 misc/ 相对 $BASE 无改动"
    exit 0
fi

echo "[警告] 以下 SDK 核心文件被修改（相对 $BASE）:" >&2
git diff --name-status "$BASE" "$TARGET" -- components lib misc >&2
exit 1
