#!/usr/bin/env bash
# =====================================================================
# DiaScan 깃허브 릴리스 자동화 스크립트
# 사용법: ./release.sh <버전> [릴리스 노트 파일]
# 예시:   ./release.sh v1.21 release_notes.txt
# =====================================================================
set -euo pipefail

REPO_OWNER="slpbabo-ai"
REPO_NAME="DiaScan"
REPO="${REPO_OWNER}/${REPO_NAME}"
EXE_PATH="/home/user/DiaScan.exe"

# --- 인자 파싱 ---
if [ $# -lt 1 ]; then
    echo "사용법: $0 <버전> [릴리스 노트 파일]"
    echo "예시:   $0 v1.21 release_notes.txt"
    exit 1
fi

TAG="$1"
RELEASE_NOTES_FILE="${2:-}"

# --- 사전 확인 ---
if [ ! -f "$EXE_PATH" ]; then
    echo "에러: 실행 파일을 찾을 수 없습니다: $EXE_PATH"
    echo "먼저 ./make_exe.sh로 빌드하세요."
    exit 1
fi

if [ -z "${GITHUB_TOKEN:-}" ]; then
    echo "에러: GITHUB_TOKEN 환경 변수가 설정되지 않았습니다."
    echo "  export GITHUB_TOKEN=ghp_xxxxxxxxxxxx"
    echo "(repo 스코프가 있는 개인용 액세스 토큰 필요)"
    exit 1
fi

# 릴리스 노트 읽기
RELEASE_BODY=""
if [ -n "$RELEASE_NOTES_FILE" ] && [ -f "$RELEASE_NOTES_FILE" ]; then
    RELEASE_BODY="$(cat "$RELEASE_NOTES_FILE")"
else
    RELEASE_BODY="DiaScan ${TAG} 릴리스"
fi

API_BASE="https://api.github.com/repos/${REPO}"

echo "========================================="
echo "DiaScan 릴리스 자동화 시작"
echo "  저장소: ${REPO}"
echo "  태그:   ${TAG}"
echo "  파일:   $EXE_PATH ($(du -h "$EXE_PATH" | cut -f1))"
echo "========================================="

# --- 1. 기존 태그/릴리스 확인 및 삭제 (재실행 시 중복 방지) ---
echo ""
echo "[1/4] 기존 태그/릴리스 확인 중..."
EXISTING_TAG=$(curl -s -o /dev/null -w "%{http_code}" \
    -H "Authorization: token ${GITHUB_TOKEN}" \
    "${API_BASE}/git/ref/tags/${TAG}" || true)

if [ "$EXISTING_TAG" = "200" ]; then
    echo "  기존 태그 ${TAG} 발견. 삭제 후 재생성합니다."
    curl -s -X DELETE \
        -H "Authorization: token ${GITHUB_TOKEN}" \
        "${API_BASE}/git/refs/tags/${TAG}" > /dev/null
    echo "  태그 삭제 완료."
else
    echo "  신규 태그입니다."
fi

# --- 2. 깃 태그 생성 (로컬) ---
echo ""
echo "[2/4] 깃 태그 ${TAG} 생성 중..."
if git rev-parse "${TAG}" >/dev/null 2>&1; then
    git tag -d "${TAG}" >/dev/null
fi
git tag "${TAG}"
git push origin "${TAG}" -f
echo "  태그 푸시 완료."

# --- 3. 깃허브 릴리스 생성 ---
echo ""
echo "[3/4] 깃허브 릴리스 생성 중..."
RELEASE_RESPONSE=$(curl -s -X POST "${API_BASE}/releases" \
    -H "Authorization: token ${GITHUB_TOKEN}" \
    -H "Accept: application/vnd.github+json" \
    -H "Content-Type: application/json" \
    -d "{
        \"tag_name\": \"${TAG}\",
        \"name\": \"DiaScan ${TAG}\",
        \"body\": $(printf '%s' "$RELEASE_BODY" | jq -Rs .),
        \"draft\": false,
        \"prerelease\": false,
        \"generate_release_notes\": false
    }")

UPLOAD_URL=$(printf '%s' "$RELEASE_RESPONSE" | jq -r '.upload_url // empty' | sed 's/{.*//')
RELEASE_ID=$(printf '%s' "$RELEASE_RESPONSE" | jq -r '.id // empty')
RELEASE_HTML_URL=$(printf '%s' "$RELEASE_RESPONSE" | jq -r '.html_url // empty')

if [ -z "$UPLOAD_URL" ] || [ -z "$RELEASE_ID" ]; then
    echo "에러: 릴리스 생성 실패."
    echo "$RELEASE_RESPONSE" | jq .
    exit 1
fi

echo "  릴리스 생성 완료: ${RELEASE_HTML_URL} (ID: ${RELEASE_ID})"

# --- 4. 에셋(DiaScan.exe) 업로드 ---
echo ""
echo "[4/4] 에셋 업로드 중: DiaScan.exe ..."
ASSET_RESPONSE=$(curl -s -X POST "${UPLOAD_URL}?name=DiaScan.exe" \
    -H "Authorization: token ${GITHUB_TOKEN}" \
    -H "Accept: application/vnd.github+json" \
    -H "Content-Type: application/octet-stream" \
    --data-binary "@${EXE_PATH}")

ASSET_STATE=$(printf '%s' "$ASSET_RESPONSE" | jq -r '.state // empty')
ASSET_URL=$(printf '%s' "$ASSET_RESPONSE" | jq -r '.browser_download_url // empty')

if [ "$ASSET_STATE" != "uploaded" ]; then
    echo "에러: 에셋 업로드 실패."
    echo "$ASSET_RESPONSE" | jq .
    exit 1
fi

echo "========================================="
echo "릴리스 완료!"
echo "  릴리스 페이지: ${RELEASE_HTML_URL}"
echo "  다운로드 URL:   ${ASSET_URL}"
echo "  파일 크기:      $(du -h "$EXE_PATH" | cut -f1)"
echo "========================================="