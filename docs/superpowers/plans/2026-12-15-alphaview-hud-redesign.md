# AlphaView Live-View HUD Redesign Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Redesign AlphaView's live-view OSD into a Sony α9 III-aligned, high-legibility cinema outline HUD (minimum 16px typography, 18–20px exposure values, top status / bottom exposure layout, and added DriveMode / WB / FocusArea telemetry).

**Architecture:** Extend `sony_prop_parser` to decode PTP `0x5013` (`DriveMode`) and provide compact HUD formatters for DriveMode, WB, and FocusArea while preserving existing long formatters for Settings. Replace the translucent top/bottom pills in `AlphaViewUi` with top/bottom subtle gradient scrims and a lightweight `OutlinedLabel` helper (4-way diagonal `#000000` shadow labels behind each foreground label) using existing `lv_font_montserrat_{16,18,20}` and `orb_font_icons_16` fonts.

**Architecture Diagram:**

```mermaid
graph TD
    subgraph "ptp/sony_prop_parser"
        P["parseSonyExtDeviceProps()"] -->|0x5013 + existing props| S["CameraOsdState"]
        S --> F["formatDriveModeShort / formatWbShort / formatFocusAreaShort"]
    end
    subgraph "ui/alphaview_ui"
        F --> U["updateOsdLabels()"]
        S --> U
        U --> Top["Top HUD Container (y=30..78)\nRow1: [M] Bat% Remain (16px)\nRow2: Drive WB Area (16px)"]
        U --> Bot["Bottom HUD Container (y=376..428)\nRow1: SS F-Stop EV (20px)\nRow2: AF-Dot AF-Mode ISO (18px)"]
        OL["OutlinedLabel Helper\n(4x #000000 ±1px + 1x fg)"] -.-> Top
        OL -.-> Bot
        Dock["showDock()"] -->|hide/show| Bot
    end
```

**Tech Stack:** C++20, ESP-IDF v5.5.6 (`esp32s3`), LVGL 9, `orb_ui_theme.hpp`, existing `lv_font_montserrat_{16,18,20}` & `orb_font_icons_16`.

**Spec:** [2026-12-15-alphaview-hud-design.md](file:///f:/Documents/GitHub/photo-orb/docs/superpowers/specs/2026-12-15-alphaview-hud-design.md)

## Global Constraints

- All OSD text MUST be `>= 16px` (`montserrat_16`, `montserrat_18`, `montserrat_20`, `orb_font_icons_16`); no `12px` text anywhere in `VIEW_LIVE` OSD.
- No new custom font files (zero Flash growth); reuse existing Montserrat and Lucide icon fonts.
- Respect 466×466 circular safe area (`w(y) - 32px`, `>= 16px` bezel margin) and `border_width = 0` on non-reticle UI containers.
- Keep `components/brookesia_core/` and `main/` untouched; keep all edits inside `components/brookesia_app_alphaview/`, `docs/apps/alphaview/UI.md`, and `AGENTS.md`.
- Do NOT run `idf.py flash` or `idf.py monitor`; verify with `idf.py build` only (0 errors, binary fits in 6 MB `factory` partition).

## Review Focus

- **Unknown or missing PTP values** (e.g. `has_drive_mode == false`, `battery_pct < 0`, `exp_mode` unknown): must render safe placeholders (`--`, `--%`, hidden mode badge) without crashes or empty broken alignment.
- **Long text overflow in circular chords** (e.g. `1/80000 F22 +3.0` on bottom row 1, `ISO 102400` on bottom row 2, `10s C.TMP EX-SP` on top row 2): must fit within `w_safe(y)` (`~200px` top1, `~275px` top2, `~293px` bot1, `~223px` bot2) without bezel clipping.
- **Static lifetime of LVGL gradient descriptors**: `lv_grad_dsc_t` passed to `lv_obj_set_style_bg_grad()` MUST be `static` (never stack-allocated), otherwise LVGL reads dangling memory on redraw.
- **Dock & OSD toggle mutual exclusion**: opening `_dock_bar` must hide the bottom HUD (and its gradient scrim if appropriate) and restore it on close only when `osd_on == true`; toggling `osd_on == false` must hide both top and bottom HUDs and gradients cleanly.
- **Redundant `lv_label_set_text` churn at 30ms tick**: `OutlinedLabel::setText()` must compare against the previous text (or cache) so unchanged strings do not trigger 5× label reallocations every 30ms tick.

---

### Task 1: Add `DriveMode (0x5013)` Parsing and Compact HUD Formatters

**Files:**
- Modify: [sony_prop_parser.hpp](file:///f:/Documents/GitHub/photo-orb/examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/sony_prop_parser.hpp)
- Modify: [sony_prop_parser.cpp](file:///f:/Documents/GitHub/photo-orb/examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/sony_prop_parser.cpp)

**Interfaces:**
- Consumes: `CameraOsdState` struct and `applyProp()` switch in `sony_prop_parser.cpp`.
- Produces:
  - `CameraOsdState::has_drive_mode` (`bool`) and `CameraOsdState::drive_mode` (`uint32_t`)
  - `const char *formatDriveModeShort(const CameraOsdState &s);`
  - `const char *formatWbShort(const CameraOsdState &s);`
  - `const char *formatFocusAreaShort(const CameraOsdState &s);`

- [ ] **Step 1: Extend `CameraOsdState` and declare compact formatters in `sony_prop_parser.hpp`**

Add `bool has_drive_mode; uint32_t drive_mode; // 0x5013` to `CameraOsdState`, and declare `formatDriveModeShort`, `formatWbShort`, and `formatFocusAreaShort` alongside the existing formatters (keeping `formatWb` and `formatFocusArea` intact for `VIEW_SETTINGS`).

- [ ] **Step 2: Parse `0x5013` and implement compact formatters in `sony_prop_parser.cpp`**

In `applyProp()`, add `case 0x5013:` storing `s.has_drive_mode = true; s.drive_mode = val;`.
Implement:
- `formatDriveModeShort(const CameraOsdState &s)`: maps `0x0001`→`"S"`, `0x0002`→`"Hi"`, `0x8010`→`"Hi+"`, `0x8015`→`"Mid"`, `0x8012`→`"Lo"`, `0x8005`→`"2s"`, `0x8003`→`"5s"`, `0x8004`→`"10s"`, bracket codes (`0x83xx`/`0x85xx`)→`"BRK"`, missing/unknown→`"--"`.
- `formatWbShort(const CameraOsdState &s)`: maps `0x0002`→`"AWB"`, `0x0004`→`"DAY"`, `0x0006`→`"TUNG"`, `0x0007`→`"FLSH"`, `0x8011`→`"SHD"`, `0x8010`→`"CLD"`, `0x8012`→`"C.TMP"`, default→`"CST"`, missing→`"--"`.
- `formatFocusAreaShort(const CameraOsdState &s)`: maps `0x0001`→`"WIDE"`, `0x0002`→`"ZONE"`, `0x0003`→`"CTR"`, `0x0101`→`"SPT-S"`, `0x0102`→`"SPT-M"`, `0x0103`→`"SPT-L"`, `0x0104`→`"EX-SP"`, `0x0201..0x0204`→`"TRK"`, default→`"MULTI"`, missing→`"--"`.

- [ ] **Step 3: Verify compilation**

Run in `f:\Documents\GitHub\photo-orb\examples\esp-idf\03_esp-brookesia`:
```powershell
idf.py build
```
Expected: Compiles `sony_prop_parser.cpp` cleanly with 0 warnings/errors.

---

### Task 2: Redesign `VIEW_LIVE` OSD to α9 III Cinema Outline HUD

**Files:**
- Modify: [alphaview_ui.hpp](file:///f:/Documents/GitHub/photo-orb/examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ui/alphaview_ui.hpp)
- Modify: [alphaview_ui.cpp](file:///f:/Documents/GitHub/photo-orb/examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ui/alphaview_ui.cpp)

**Interfaces:**
- Consumes: `formatShutter`, `formatAperture`, `formatIso`, `formatEv`, `formatFocusMode`, `formatExpMode`, `formatDriveModeShort`, `formatWbShort`, `formatFocusAreaShort` from `ptp/sony_prop_parser.hpp`; `ORB_ICON_BATTERY`, `orb_font_icons_16`, `orb_ui::COL_*` from `orb_ui_theme.hpp`.
- Produces: Redesigned `buildLiveView()`, `updateOsdLabels()`, `showDock()`, and `destroy()` in `AlphaViewUi`.

- [ ] **Step 1: Define `OutlinedLabel` helper struct and update `VIEW_LIVE` widget members in `alphaview_ui.hpp`**

Add a private nested struct `OutlinedLabel`:
- Members: `lv_obj_t *wrap = nullptr`, `lv_obj_t *bg[4] = {}`, `lv_obj_t *fg = nullptr`, `char last_text[32] = {}`, `uint32_t last_color = 0xFFFFFFFFU`.
- Methods: `create(lv_obj_t *parent, const lv_font_t *font, uint32_t fg_hex, const char *init_text)`, `setText(const char *txt)` (no-op if unchanged), `setColor(uint32_t hex)` (no-op if unchanged), `reset()` (null pointers).
- Replace old `_osd_top_pill`, `_lbl_osd_top1`, `_lbl_osd_top2`, `_osd_bot_pill`, `_lbl_osd_bot` with:
  - `_osd_top_grad`, `_osd_top_wrap`, `_badge_mode`, `_lbl_mode`, `_ol_bat_icon`, `_ol_bat_pct`, `_ol_remain`, `_ol_drive`, `_ol_wb`, `_ol_area`
  - `_osd_bot_grad`, `_osd_bot_wrap`, `_ol_ss`, `_ol_ap`, `_ol_ev`, `_af_dot`, `_ol_af_mode`, `_ol_iso`

- [ ] **Step 2: Implement `OutlinedLabel` and rebuild `VIEW_LIVE` HUD in `alphaview_ui.cpp`**

In `OutlinedLabel::create`:
- Create a transparent, non-scrollable, non-clickable container `wrap` with `LV_SIZE_CONTENT` × `LV_SIZE_CONTENT` and `pad_all = 1` (reserving 1px outline margin around `fg` so `bg[0..3]` are never clipped).
- Create 4 `#000000` `bg[0..3]` labels with `LV_OBJ_FLAG_IGNORE_LAYOUT` aligned to `LV_ALIGN_CENTER` at offsets `(-1,-1), (+1,-1), (-1,+1), (+1,+1)`.
- Create `fg` label (participating in `wrap`'s content sizing) with the target font and color, aligned center.

In `buildLiveView()`:
- Add top gradient scrim (`_osd_top_grad`, `466×96`, `y=0`, static `lv_grad_dsc_t` `#000000 LV_OPA_55` → `LV_OPA_TRANSP`, non-clickable) and bottom gradient scrim (`_osd_bot_grad`, `466×104`, `y=362`, static `lv_grad_dsc_t` `LV_OPA_TRANSP` → `#000000 LV_OPA_60`, non-clickable), placed after `_reticles` and before HUD text wrappers.
- **Top HUD (`_osd_top_wrap`)**: transparent column flex container aligned `LV_ALIGN_TOP_MID` at `y = 28`, `pad_row = 4`:
  - Row 1 (flex row, `pad_column = 10`): `_badge_mode` (`#0EA5E9` pill, `radius = 6`, `pad_hor = 7`, `pad_ver = 1`, `montserrat_16` `#FFFFFF`), battery group (`_ol_bat_icon` `orb_font_icons_16` + `_ol_bat_pct` `montserrat_16`, `pad_column = 3`), `_ol_remain` (`montserrat_16`).
  - Row 2 (flex row, `pad_column = 12`): `_ol_drive`, `_ol_wb`, `_ol_area` (all `montserrat_16`, default `#E4E4E7`).
- **Bottom HUD (`_osd_bot_wrap`)**: transparent column flex container aligned `LV_ALIGN_BOTTOM_MID` at `y = -36` (`bottom = 430`), `pad_row = 4`:
  - Row 1 (flex row, `pad_column = 14`): `_ol_ss`, `_ol_ap`, `_ol_ev` (all `montserrat_20`, `#FFFFFF`).
  - Row 2 (flex row, `pad_column = 12`): AF group (`_af_dot` `12×12` circle with `border_width = 2`, `border_color = #000000` for outline/hollow contrast + `_ol_af_mode` `montserrat_18`, `pad_column = 6`), `_ol_iso` (`montserrat_18`).
- Move `_lbl_review_pill` to `y = 92` (`montserrat_16`) so it never overlaps the new 2-row top HUD.

- [ ] **Step 3: Update `updateOsdLabels()`, `showDock()`, and `destroy()` in `alphaview_ui.cpp`**

- `showDock(bool show)`: hide `_osd_bot_wrap` and `_osd_bot_grad` when `show == true`; restore both when `show == false && _ctrl.prefs().osd_on`.
- `updateOsdLabels(const UiSnapshot &snap)`:
  - Toggle `_osd_top_grad` / `_osd_top_wrap` by `osd_on`, and `_osd_bot_grad` / `_osd_bot_wrap` by `osd_on && !_dock_visible`.
  - Update `[M]` badge (hide `_badge_mode` if `formatExpMode` is empty).
  - Battery color: `<= 10%` → `0xF87171`, `<= 20%` → `0xFACC15`, else `0xFFFFFF`.
  - Remaining shots: `0` → `0xF87171`, else `0xFFFFFF`.
  - Drive mode: `"Hi+"` or `"Hi"` → `0x38BDF8`, else `0xE4E4E7`.
  - EV color: `snap.osd.has_ev && snap.osd.ev_x1000 != 0` → `0xFACC15`, else `0xFFFFFF`.
  - AF dot (CUD redundant shape + color):
    - Focused (`0x02`/`0x06`): `bg = 0x22C55E (LV_OPA_COVER)`, `border = 0x000000 (2px)`
    - Tracking (`0x03`): `bg = 0x38BDF8 (LV_OPA_COVER)`, `border = 0x000000 (2px)`
    - Unfocused/unknown: `bg = LV_OPA_TRANSP`, `border = 0xA1A1AA (2px)` (hollow ring)
  - Focus mode: `"MF"` → `0xFACC15`, else `0xFFFFFF`.
- `destroy()`: reset all new widget pointers and `OutlinedLabel` instances to `nullptr`.

- [ ] **Step 4: Build firmware to verify**

Run in `f:\Documents\GitHub\photo-orb\examples\esp-idf\03_esp-brookesia`:
```powershell
idf.py build
```
Expected: Build succeeds with 0 errors and `esp-brookesia.bin` fits comfortably within the 6 MB `factory` partition.

---

### Task 3: Synchronize Docs & Reflection (`UI.md` and `AGENTS.md`)

**Files:**
- Modify: [UI.md](file:///f:/Documents/GitHub/photo-orb/docs/apps/alphaview/UI.md)
- Modify: [AGENTS.md](file:///f:/Documents/GitHub/photo-orb/AGENTS.md)

- [ ] **Step 1: Update `docs/apps/alphaview/UI.md`**

Update Section 3 (`VIEW_LIVE` layout) to reflect the α9 III-aligned top/bottom HUD, 16–20px font floor, `OutlinedLabel` + gradient scrims, CUD color/shape states, DriveMode/WB/FocusArea telemetry, and `REVIEW` pill Y coordinate.

- [ ] **Step 2: Append concise reflection note to `AGENTS.md`**

Document the architectural decision (minimum 16px OSD floor on 1.75" round AMOLED, 4-way diagonal `#000000` `OutlinedLabel` with dirty-text caching, static `lv_grad_dsc_t` scrims, and α9 III top/bottom alignment) in Section 5 of `AGENTS.md`.
