#!/usr/bin/env bash
# =====================================================================
# DiaScan 버전 자동 생성 스크립트
# git 태그/커밋 기반으로 version_auto.h를 생성하여 make_exe.sh 호출 전 실행됨
# =====================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HEADER="$SCRIPT_DIR/src/version_auto.h"

# --- 버전 문자열 결정 ---
VERSION=""

# 1) git 태그가 있으면 사용 (예: v1.20, v1.21)
if git -C "$SCRIPT_DIR" describe --tags --exact-match >/dev/null 2>&1; then
    VERSION=$(git -C "$SCRIPT_DIR" describe --tags --exact-match)
# 2) 가장 가까운 태그 + 커밋 횟수 (예: v1.20-3-gabc1234)
elif git -C "$SCRIPT_DIR" describe --tags >/dev/null 2>&1; then
    VERSION=$(git -C "$SCRIPT_DIR" describe --tags)
# 3) 태그가 전혀 없으면 커밋 기반 버전
elif git -C "$SCRIPT_DIR" rev-parse --git-dir >/dev/null 2>&1; then
    COMMIT_COUNT=$(git -C "$SCRIPT_DIR" rev-list --count HEAD 2>/dev/null || echo 0)
    SHORT_HASH=$(git -C "$SCRIPT_DIR" rev-parse --short HEAD 2>/dev/null || echo "unk")
    VERSION="v0.0.0-$COMMIT_COUNT"
else
    # git 저장소가 아니면 타임스탬프 사용
    VERSION="v$(date +%Y.%m.%d-%H%M)"
fi

# 앞에 있는 'v' 제거 (내부 비교용) — 표시용은 별도
DISPLAY_VERSION="$VERSION"
if [[ "$VERSION" == v* ]]; then
    INTERNAL_VERSION="${VERSION#v}"
else
    INTERNAL_VERSION="$VERSION"
fi

# --- 헤더 생성 ---
cat > "$HEADER" <<EOF
// =====================================================================
// 이 파일은 generate_version.sh에 의해 자동 생성됩니다. 직접 수정하지 마세요.
// =====================================================================
#ifndef VERSION_AUTO_H
#define VERSION_AUTO_H

#define APP_VERSION_DISPLAY   L"$DISPLAY_VERSION"
#define APP_VERSION_STRING    "$INTERNAL_VERSION"
#define APP_VERSION_WIDE      L"$INTERNAL_VERSION"

// 예: "DiaScan v1.20" 또는 "DiaScan v1.20-3"
#define APP_WINDOW_TITLE      L"DiaScan " APP_VERSION_DISPLAY

// WinHTTP User-Agent: "DiaScan/1.20"
#define APP_USER_AGENT        L"DiaScan/" APP_VERSION_WIDE

#endif // VERSION_AUTO_H
EOF

echo "[version] 생성됨: $HEADER"
echo "[version] 버전: $DISPLAY_VERSION (내부: $INTERNAL_VERSION)"