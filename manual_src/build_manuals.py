import base64, os

IMG_DIR = "/var/tmp/winbuild/manual_imgs"

def b64_img(filename):
    p = os.path.join(IMG_DIR, filename)
    with open(p, "rb") as f:
        enc = base64.b64encode(f.read()).decode("ascii")
    return f"data:image/png;base64,{enc}"

fig1 = b64_img("fig1_main_ui.png")
fig2 = b64_img("fig2_detail_settings.png")

html_content = f"""<!DOCTYPE html>
<html lang="ko">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>DiaScan 사용설명서 (1단계 시험 제작 버전 v1.04)</title>
<style>
  @page {{
    size: A4 portrait;
    margin: 13mm 14mm 15mm 14mm;
    @bottom-center {{
      content: "DiaScan 사용설명서 v1.04  |  페이지 " counter(page) " / " counter(pages);
      font-family: "NanumSquare", "NanumGothic", "Malgun Gothic", sans-serif;
      font-size: 8.5pt;
      color: #64748b;
    }}
  }}

  * {{
    box-sizing: border-box;
  }}

  body {{
    margin: 0;
    padding: 0;
    font-family: "NanumSquare", "NanumGothic", "Malgun Gothic", "Apple SD Gothic Neo", sans-serif;
    color: #1e293b;
    background-color: #f8fafc;
    line-height: 1.58;
    font-size: 10pt;
  }}

  .container {{
    max-width: 960px;
    margin: 0 auto;
    background: #ffffff;
    padding: 28px 34px;
  }}

  @media print {{
    body {{
      background: #ffffff;
    }}
    .container {{
      max-width: 100%;
      padding: 0;
    }}
  }}

  .hero {{
    background: linear-gradient(135deg, #0f172a 0%, #1e3a8a 100%);
    color: #ffffff;
    border-radius: 12px;
    padding: 24px 28px;
    margin-bottom: 18px;
  }}
  .hero-badge {{
    display: inline-block;
    background: rgba(56, 189, 248, 0.22);
    border: 1px solid #38bdf8;
    color: #bae6fd;
    font-size: 8.5pt;
    font-weight: 700;
    padding: 3px 10px;
    border-radius: 999px;
    margin-bottom: 8px;
  }}
  .hero h1 {{
    margin: 0 0 6px 0;
    font-size: 20pt;
    letter-spacing: -0.3px;
  }}
  .hero p {{
    margin: 0;
    color: #cbd5e1;
    font-size: 10pt;
  }}

  .summary-grid {{
    display: table;
    width: 100%;
    border-collapse: separate;
    border-spacing: 8px 0;
    margin: 0 -8px 18px -8px;
  }}
  .summary-item {{
    display: table-cell;
    width: 33.33%;
    background: #f1f5f9;
    border: 1px solid #cbd5e1;
    border-top: 3px solid #0284c7;
    border-radius: 8px;
    padding: 10px 12px;
    vertical-align: top;
  }}
  .summary-item strong {{
    display: block;
    color: #0f172a;
    font-size: 9.8pt;
    margin-bottom: 4px;
  }}

  h2 {{
    font-size: 14pt;
    color: #0f172a;
    border-bottom: 2px solid #e2e8f0;
    padding-bottom: 6px;
    margin-top: 26px;
    margin-bottom: 12px;
  }}

  h3 {{
    font-size: 11.5pt;
    color: #1e3a8a;
    margin-top: 18px;
    margin-bottom: 8px;
  }}

  .img-box {{
    text-align: center;
    margin: 18px 0;
    border: 1px solid #e2e8f0;
    border-radius: 10px;
    padding: 8px;
    background: #ffffff;
    box-shadow: 0 1px 3px rgba(0,0,0,0.05);
  }}
  .img-box img {{
    max-width: 100%;
    height: auto;
    border-radius: 6px;
  }}
  .img-caption {{
    margin-top: 8px;
    font-size: 9pt;
    color: #64748b;
    font-style: italic;
    text-align: center;
  }}

  ul {{
    margin: 0 0 16px 20px;
    padding: 0;
  }}
  li {{
    margin-bottom: 6px;
    line-height: 1.5;
  }}

  .badge {{
    display: inline-block;
    background: #dbeafe;
    color: #1e40af;
    font-size: 8.5pt;
    font-weight: 600;
    padding: 2px 8px;
    border-radius: 4px;
    margin-right: 6px;
  }}

  .note-box {{
    background: #eff6ff;
    border: 1px solid #bfdbfe;
    border-left: 4px solid #3b82f6;
    border-radius: 6px;
    padding: 10px 14px;
    margin: 16px 0;
    font-size: 9.5pt;
  }}

  .footer {{
    margin-top: 32px;
    padding-top: 14px;
    border-top: 1px solid #e2e8f0;
    font-size: 9pt;
    color: #64748b;
    text-align: center;
  }}

</style>
</head>
<body>
<div class="container">

  <!-- Cover -->
  <div class="hero">
    <span class="hero-badge">1단계(시험 제작) · v1.04</span>
    <h1>DiaScan 사용설명서</h1>
    <p>단순화된 5열 테이블 UI · 수동 캐릭명/서버명 입력 · 다이아 인식 상세 설정 · 서버별 다이아 합계 · 헤더 클릭 정렬</p>
  </div>

  <!-- Summary -->
  <div class="summary-grid">
    <div class="summary-item">
      <strong>1. 메인 창 단순화</strong><br>
      No | 휴대폰 시리얼 | 캐릭명 | 서버명 | 다이아 : &lt;합계&gt;<br>
      헤더 클릭 시 서버명·다이아 정렬 (▲/▼)
    </div>
    <div class="summary-item">
      <strong>2. 수동 캐릭명/서버명 입력</strong><br>
      캐릭터명과 서버명은 수동 입력, 다이아만 OCR 인식<br>
      셀 더블클릭으로 인라인 편집
    </div>
    <div class="summary-item">
      <strong>3. 상세 설정 페이지</strong><br>
      더블클릭 시 ROI 드래그 &amp; 전처리 튜닝<br>
      서버별 다이아 합계는 상태 표시줄에 표시
    </div>
  </div>

  <!-- Section 1: Simplified Main UI -->
  <h2>1. 단순화된 메인 창 UI</h2>
  <p>사용자가 요청한 대로, 기존의 복잡한 UI를 제거하고 <strong>5개의 열(No | 휴대폰 시리얼 | 캐릭명 | 서버명 | 다이아)</strong>만 표시하는 콤팩트한 리스트 뷰로 재설계되었습니다.</p>
  <ul>
    <li><strong>No</strong>: 기기 번호</li>
    <li><strong>휴대폰 시리얼</strong>: ADB 연결 시리얼 번호 (기기 식별)</li>
    <li><strong>캐릭명</strong>: 수동 입력 (더블클릭 또는 F2 키, Enter 저장)</li>
    <li><strong>서버명</strong>: 수동 입력 (더블클릭 또는 메뉴, Enter 저장)</li>
    <li><strong>다이아 : &lt;합계&gt;</strong>: 다이아몬드 OCR 결과 및 전체 합계 (실패 시 마지막 유효값 유지)</li>
  </ul>
  <div class="img-box">
    <img src="{fig1}" alt="DiaScan Main Window UI">
    <div class="img-caption">그림 1. 단순화된 메인 창 UI (5열 테이블 및 하단 컨트롤 바)</div>
  </div>

  <!-- Section 1.5: Column Header Sorting -->
  <h2>1.5. 컬럼 헤더 클릭 정렬 (서버명 / 다이아)</h2>
  <p><strong>서버명(3열)</strong>과 <strong>다이아(4열)</strong> 컬럼 헤더를 클릭하면 해당 기준으로 정렬됩니다. 같은 헤더를 반복 클릭하면 오름차순(▲)과 내림차순(▼)이 토글됩니다.</p>
  <ul>
    <li><strong>서버명 정렬</strong>: 서버명 가나다순으로 휴대폰 목록을 재배열합니다. 동일 서버명은 시리얼 순으로 secondary 정렬됩니다.</li>
    <li><strong>다이아 정렬</strong>: 다이아몬드 개수 순으로 목록을 재배열합니다. 동일 값은 시리얼 순으로 secondary 정렬됩니다.</li>
    <li><strong>선택 행 보존</strong>: 정렬 전 선택 중이던 행은 정렬 후에도 선택 상태가 유지됩니다.</li>
    <li><strong>정렬 표시</strong>: 정렬된 컬럼 헤더에 ▲(오름차순) 또는 ▼(내림차순) 화살표가 표시됩니다.</li>
    <li><strong>No 자동 재부여</strong>: 정렬 후 No(기기 번호)는 1부터 자동으로 다시 부여됩니다.</li>
  </ul>
  <div class="note-box">
    <strong>사용 방법:</strong> 리스트 상단의 "서버명" 또는 "다이아 : <합계>" 헤더를 마우스로 클릭하세요.<br>
    정렬 적용 시 상태 표시줄에 "[정렬] 서버명 오름차순 | 서버A: 128,450 | 서버B: 64,225 | 총계: 192,675"와 같이 정렬 기준과 서버별 합계가 함께 표시됩니다.
  </div>

  <!-- Section 1.6: Per-Server Diamond Sum Status Bar -->
  <h2>1.6. 서버별 다이아몬드 합계 (상태 표시줄)</h2>
  <p>하단 상태 표시줄에 <strong>서버별 다이아몬드 합계</strong>가 표시됩니다. 각 휴대폰의 서버명을 입력한 후 스캔을 수행하면, 동일 서버에 속한 기기들의 다이아몬드 개수가 합산되어 상태 표시줄에 출력됩니다.</p>
  <ul>
    <li><strong>표시 형식</strong>: 서버A: 128,450 | 서버B: 64,225 | 총계: 192,675</li>
    <li><strong>업데이트 시점</strong>: 스캔 완료 후, 다이아 인식 상세 설정 창에서 인식 결과 적용 시, 목록 로드 시, 서버명 변경 후</li>
    <li><strong>목적</strong>: 여러 기기의 다이아몬드를 서버별로 빠르게 집계하여 현황 확인</li>
    <li><strong>서버 미지정</strong>: 서버명을 입력하지 않은 기기는 "(서버미지정)"으로 그룹화되어 표시됩니다.</li>
  </ul>

  <!-- Section 2: Manual Character Name & Diamond-Only OCR -->
  <h2>2. 수동 캐릭명 입력 및 다이아 전용 OCR</h2>
  <p>캐릭터명 인식의 불안정성을 해결하기 위해 캐릭터명 OCR을 완전히 제거하고, 사용자가 <strong>수동으로 캐릭명을 입력</strong>하도록 변경되었습니다. 다이아몬드 인식은 <strong>eng.traineddata</strong>를 활용한 숫자 전용 OCR로 최적화되었습니다.</p>
  <ul>
    <li><strong>캐릭명 입력</strong>: 리스트 테이블의 캐릭명 셀을 더블클릭(또는 F2)하여 직접 입력하고 Enter로 저장</li>
    <li><strong>서버명 입력</strong>: 리스트 테이블의 서버명 셀을 더블클릭하여 직접 입력하고 Enter로 저장</li>
    <li><strong>다이아 인식</strong>: 숫자 및 쉼표(,) 전용 화이트리스트 적용, 94%+ 정확도 유지</li>
    <li><strong>설정 저장</strong>: 입력된 캐릭명, 서버명과 다이아 합계는 <code>DiaScan_config.json</code>에 자동 저장</li>
  </ul>

  <!-- Section 3: Double-Click Detail Settings -->
  <h2>3. 다이아 인식 상세 설정 페이지</h2>
  <p>메인 리스트에서 특정 행을 <strong>더블클릭</strong>하면 해당 휴대폰 전용 상세 설정 창이 열립니다. 여기서 ROI 영역 드래그, 전처리 튜닝(확대 배율, 흑백 모드, 임계값) 및 프로필 저장을 수행합니다.</p>
  <div class="img-box">
    <img src="{fig2}" alt="Diamond Recognition Detail Settings Window">
    <div class="img-caption">그림 2. 다이아 인식 상세 설정 페이지 (더블클릭 시 열림, ROI 드래그 &amp; 전처리 튜닝)</div>
  </div>
  <ul>
    <li><strong>다이아 셀 더블클릭</strong>: 다이아 인식 상세 설정 창 열림</li>
    <li><strong>캐릭명/서버명 셀 더블클릭</strong>: 해당 필드 인라인 편집</li>
    <li><strong>ROI 드래그</strong>: 마우스로 녹색 다이아 영역 박스 드래그</li>
    <li><strong>전처리 튜닝</strong>: 확대 배율, 흑백 모드, 임계값 실시간 조정</li>
    <li><strong>프로필 저장</strong>: 글로벌, 해상도별(WxH), 시리얼별 저장 지원</li>
    <li><strong>미리보기</strong>: 원본 화면 및 전처리 화면 듀얼 비교</li>
  </ul>

  <!-- Section 4: Safety & Deployment -->
  <h2>4. 안전성 및 배포</h2>
  <ul>
    <li><strong>읽기 전용</strong>: ADB screencap만 사용 (터치/입력 주입 없음)</li>
    <li><strong>휴대용 단일 실행파일</strong>: <code>DiaScan.exe</code> (약 27MB, Tesseract + ADB 포함)</li>
    <li><strong>설정 파일</strong>: <code>DiaScan_config.json</code> (실행파일 옆에 저장)</li>
  </ul>

  <div class="footer">
    DiaScan.exe (1단계 시험 제작 v1.04) | 2026년 11월 26일 제작 | Arena.ai Agent Mode
  </div>

</div>
</body>
</html>
"""
