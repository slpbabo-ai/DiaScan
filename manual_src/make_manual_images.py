import os
from PIL import Image, ImageDraw, ImageFont

OUT_DIR = "/var/tmp/winbuild/manual_imgs"
os.makedirs(OUT_DIR, exist_ok=True)

FONT_B = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_R = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"

def fnt(bold, sz):
    return ImageFont.truetype(FONT_B if bold else FONT_R, sz)

# Load the newly generated screenshots
shot_main = Image.open("/home/user/win_exe_workspace/manual_src/shots/shot_main.png").convert("RGBA")
shot_detail = Image.open("/home/user/win_exe_workspace/manual_src/shots/shot_detail.png").convert("RGBA")

# Resize shot_main to fit cleanly in the manual (width ~ 800)
w_main, h_main = shot_main.size
scale_main = 800.0 / w_main
shot_main_small = shot_main.resize((int(w_main * scale_main), int(h_main * scale_main)), Image.Resampling.LANCZOS)

# Resize shot_detail to fit (width ~ 600)
w_det, h_det = shot_detail.size
scale_det = 600.0 / w_det
shot_det_small = shot_detail.resize((int(w_det * scale_det), int(h_det * scale_det)), Image.Resampling.LANCZOS)

# ==============================================================================
# FIG 1: Main Window UI (Simplified 4-column table)
# ==============================================================================
w1, h1 = shot_main_small.size
fig1 = Image.new("RGB", (w1 + 40, h1 + 100), (241, 245, 249))
fig1.paste(shot_main_small, (20, 30))
d1 = ImageDraw.Draw(fig1)
d1.text((20, 10), "1단계(시험 제작) - 단순화된 메인 창 UI (5열 테이블: No | 휴대폰 시리얼 | 캐릭명 | 서버명 | 다이아 : <합계>)", font=fnt(True, 16), fill=(30, 41, 59))
d1.text((20, h1 + 45), "※ 행을 더블클릭하면 [다이아 인식 상세 설정] 페이지가 열립니다. (수동 캐릭명 입력 지원)", font=fnt(False, 14), fill=(64, 78, 98))
fig1.save(os.path.join(OUT_DIR, "fig1_main_ui.png"), quality=95)

# ==============================================================================
# FIG 2: Detail Settings Window (Double-Click)
# ==============================================================================
w2, h2 = shot_det_small.size
fig2 = Image.new("RGB", (w2 + 40, h2 + 100), (241, 245, 249))
fig2.paste(shot_det_small, (20, 30))
d2 = ImageDraw.Draw(fig2)
d2.text((20, 10), "1단계(시험 제작) - 다이아 인식 상세 설정 페이지 (더블클릭 시 열림, ROI 드래그 & 전처리 튜닝)", font=fnt(True, 16), fill=(30, 41, 59))
d2.text((20, h2 + 45), "※ 해상도별/시리얼별/전체 프로필 저장 가능, 실시간 원본/전처리 듀얼 미리보기 지원", font=fnt(False, 14), fill=(64, 78, 98))
fig2.save(os.path.join(OUT_DIR, "fig2_detail_settings.png"), quality=95)

print("Generated manual images in", OUT_DIR)
