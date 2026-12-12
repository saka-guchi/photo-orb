# Pocket Watch App & Sleep-Resilient Clock Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add an interactive antique pocket watch app (`Watch` — OMEGA Chronotachymètre / Cal.19''' movement with 3D horizontal flip and chronograph) to the 466×466 circular AMOLED launcher, expand the launcher to 4 icons per page (2×2), and prevent wall-clock drift across ESP32-S3 Light Sleep via `INT_8MD256`, SNTP auto-sync, and NVS checkpoints.

**Architecture:** `orb_sys` owns the 2×2 launcher stylesheet and sleep-resilient wall-clock service (NVS checkpoint restore/save, `INT_8MD256` pre-sleep calibration, and background Wi-Fi STA + SNTP sync on boot and Light Sleep wake). `tools/gen_watch_assets.py` pre-renders high-resolution 466×466 Baseline JPEGs (front enamel dial, back engraved Cal.19''' bridges), compact ARGB8888 C-array sprites, and the 112×112 launcher icon into `components/brookesia_app_watch/assets/`. `brookesia_app_watch` registers as a fullscreen Brookesia plugin, decodes both JPEGs into PSRAM RGB565 via `esp_new_jpeg`, animates hands and Cal.19''' mechanics at 30fps via `lv_timer`, flips views via 350ms `scale_x` + shading overlay, and exposes chronograph Start/Stop/Reset and Home exit via a Photo-style overlay dock (plus direct column-wheel tap on the back view).

**Architecture Diagram:**

```mermaid
graph TD
    subgraph "Build-Time Asset Pipeline"
        PY[tools/gen_watch_assets.py] --> JPG[watch_dial_front.jpg & watch_movement_back.jpg]
        PY --> SPR[watch_sprites.c & watch_assets_layout.h]
        PY --> ICO[icon_watch_112_112.c]
    end

    subgraph "orb_sys (System Services)"
        ST[buildRoundStylesheet 2x2 Launcher]
        CLK[time_sync: NVS + SNTP + INT_8MD256 Cal]
        SLP[Light Sleep / Wake Hook] --> CLK
        WIFI[wifi_sta.cpp] --> CLK
    end

    subgraph "brookesia_app_watch (Fullscreen Plugin)"
        APP[WatchApp: Brookesia Lifecycle] --> UI[WatchUi]
        JPG -->|esp_new_jpeg -> PSRAM RGB565| UI
        SPR --> UI
        UI --> FRONT[Front Dial + 4 Breguet/Chrono Hands]
        UI --> BACK[Back Cal.19''' + 2.5Hz Balance + Gears + Column Wheel]
        UI --> FLIP[350ms 3D Horizontal Flip scale_x + Shade]
        UI --> OV[Overlay Dock: Play/Pause, Reset, Home]
    end
```

**Tech Stack:** ESP-IDF v5.5.6 (ESP32-S3, 8 MB Octal PSRAM, 32 MB Flash), LVGL 9, `esp-brookesia`, `espressif/esp_new_jpeg`, `esp_sntp`, Python 3 + Pillow (`10.4.0`) + NumPy (`1.26.4`).

**Spec:** [docs/apps/watch/DESIGN.md](file:///f:/Documents/GitHub/photo-orb/docs/apps/watch/DESIGN.md)

## Global Constraints

- Target: `esp32s3` / ESP-IDF v5.5.6; `examples/esp-idf/03_esp-brookesia/build/esp-brookesia.bin` MUST compile with 0 errors and fit comfortably in the 6 MB `factory` partition.
- Never modify `components/brookesia_core/`, `main/CMakeLists.txt`, `main/idf_component.yml`, or any directory outside the allowed edit paths in `AGENTS.md`.
- Never run `idf.py flash` or `idf.py monitor` automatically without explicit user approval.
- Keep `orb_sys::configureInternalDmaDrawBuffers()` intact; all large frame buffers (2 × 466×466×2 = 868 KB RGB565) MUST be allocated in PSRAM (`MALLOC_CAP_SPIRAM`) and freed in `close()` / `cleanResource()`.
- Follow `docs/system/DESIGN_SYSTEM.md`: fullscreen app uses `HIDE` / `HIDE` / `enable_navigation_gesture = 0`; overlay buttons are `>= 46×46 px`, `gap >= 14 px`, `border_width = 0`, `shadow_width = 0`, Lucide monochrome icons (`orb_font_icons_22`), ASCII English labels only.
- Delete all `lv_timer_t` and `lv_anim_t` instances and null widget pointers in `WatchUi::destroy()`.

## Review Focus

1. **Touch input during 350ms 3D flip animation:** Rapid swipes or taps mid-flip must be ignored cleanly without leaving sprites hidden, `scale_x != 256`, or both views visible/hidden simultaneously.
2. **PSRAM allocation / cleanup across repeated open/close cycles:** Opening and closing `Watch` repeatedly must not leak the 868 KB RGB565 buffers or leave dangling `lv_timer` / `lv_anim` callbacks accessing freed memory.
3. **Chronograph wrap-around and state persistence across sleep/reopen:** Elapsed time exceeding 15 minutes (900,000 ms) must wrap the 15-minute sub-dial smoothly without overflow, and a running chronograph must keep accurate `esp_timer_get_time()` elapsed time across screen sleep or app exit/reopen.
4. **SNTP background sync vs Photo SoftAP / manual Wi-Fi:** Background SNTP sync on wake must never disconnect or interfere with an active SoftAP transfer or active user Wi-Fi session, and must disconnect STA after sync only if it initiated the connection itself.
5. **1970 epoch / unset clock edge case:** If no Wi-Fi has ever synced and NVS has no saved timestamp, `Watch` hands must still render valid angles (no NaN/negative modulo crash) and NVS must not save an invalid `< 2023` timestamp.

---

### Task 1: Launcher 2×2 Layout + Sleep-Resilient Clock (`orb_sys` + `sdkconfig.defaults`)

**Files:**
- Modify: `examples/esp-idf/03_esp-brookesia/sdkconfig.defaults`
- Modify: `examples/esp-idf/03_esp-brookesia/components/orb_sys/CMakeLists.txt`
- Modify: `examples/esp-idf/03_esp-brookesia/components/orb_sys/include/orb_sys.hpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/orb_sys/orb_sys.cpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/orb_sys/time_sync.cpp`
- Modify: `docs/system/DESIGN_SYSTEM.md`

**Interfaces:**
- Produces (in `namespace orb_sys`, declared in `orb_sys.hpp`):
  - `void initWallClockFromNvs(void);` — sets `TZ="JST-9"` + `tzset()`, restores `sys_cfg/wall_ts` (`int64_t`) if system epoch `< 1700000000` and stored value `>= 1700000000`.
  - `void saveWallClockToNvs(void);` — writes current `time(nullptr)` to `sys_cfg/wall_ts` if `>= 1700000000`.
  - `void triggerBackgroundTimeSync(bool disconnect_after);` — spawns/wakes a lightweight FreeRTOS task (`4096 B` stack) that skips if SoftAP/Wi-Fi is already busy in transfer mode, otherwise connects saved Wi-Fi STA (if not already connected), runs `esp_sntp` (`ntp.nict.jp`, `pool.ntp.org`), waits up to 12 s for valid sync, calls `saveWallClockToNvs()`, and disconnects STA if `disconnect_after && self_connected`.

- [ ] **Step 1: Enable `INT_8MD256` RTC clock source in `sdkconfig.defaults`**
  Add:
  ```ini
  CONFIG_RTC_CLK_SRC_INT_8MD256=y
  ```
  (Note: after editing `sdkconfig.defaults`, delete or reconfigure `sdkconfig` or run `idf.py reconfigure` during verification so the new default takes effect.)

- [ ] **Step 2: Update `buildRoundStylesheet()` in `components/orb_sys/orb_sys.cpp` for 2×2 (4 icons/page)**
  Update `AppLauncherData` inside `buildRoundStylesheet()`:
  ```cpp
  al.table.default_num = 1;
  al.table.size = StyleSize::RECT(312, 312);
  al.indicator.main_size = StyleSize::RECT_W_PERCENT(100, 32);
  al.indicator.main_layout_bottom_offset = 18;
  al.icon.main.size = StyleSize::SQUARE(136);
  al.icon.main.layout_row_pad = 6;
  al.icon.image.default_size = StyleSize::SQUARE(88);
  al.icon.image.press_size = StyleSize::SQUARE(80);
  al.icon.label.text_font = StyleFont::SIZE(16);
  ```

- [ ] **Step 3: Implement `components/orb_sys/time_sync.cpp` and register in `CMakeLists.txt`**
  - Add `"time_sync.cpp"` to `SRCS` and `lwip` to `REQUIRES` in `components/orb_sys/CMakeLists.txt`.
  - Declare `initWallClockFromNvs()`, `saveWallClockToNvs()`, `triggerBackgroundTimeSync(bool disconnect_after)` in `orb_sys.hpp`.
  - Implement NVS load/save (`sys_cfg/wall_ts`, guarded by `>= 1700000000` to satisfy Review Focus #5), `TZ="JST-9"`, and non-blocking FreeRTOS SNTP sync task using `esp_netif_sntp.h` (`esp_netif_sntp_init` / `esp_netif_sntp_sync_wait` / `esp_netif_sntp_deinit`). Guard against concurrent runs with an atomic/mutex flag and never touch Wi-Fi if `isWifiActive()` reports an external/AP session (Review Focus #4).

- [ ] **Step 4: Wire clock hooks into `components/orb_sys/orb_sys.cpp`**
  - In `initNvsOnce()` / `startSystemServices()`: call `initWallClockFromNvs()`, and schedule `triggerBackgroundTimeSync(true)` after boot.
  - Right before `esp_light_sleep_start()` in `enterHardwareLightSleep()`:
    1. Call `saveWallClockToNvs()`.
    2. Recalibrate the 8MHz/256 slow clock against the 40MHz crystal (`esp_clk_slowclk_cal_set(rtc_clk_cal(RTC_CAL_8MD256, 512))` via `soc/rtc.h` & `esp_private/esp_clk.h`).
  - Right after Light Sleep wake-up completes (after screen/LVGL resume): call `triggerBackgroundTimeSync(true)` so Wi-Fi corrects any residual sleep drift in the background.

- [ ] **Step 5: Synchronize `docs/system/DESIGN_SYSTEM.md` §7.1 launcher table dimensions**
  Update the documented launcher dimensions to `312×312`, `icon.main.size = 136×136`, `image.default_size = 88×88` / `press_size = 80×80` (2×2 = 4 icons per page).

---

### Task 2: High-Resolution Watch Asset Generator (`tools/gen_watch_assets.py`) & Generated Assets

**Files:**
- Create: `tools/gen_watch_assets.py`
- Create (generated): `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/assets/watch_dial_front.jpg`
- Create (generated): `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/assets/watch_movement_back.jpg`
- Create (generated): `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/assets/watch_assets_layout.h`
- Create (generated): `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/assets/watch_sprites.c`
- Create (generated): `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/assets/icon_watch_112_112.c`

**Interfaces:**
- Produces `watch_assets_layout.h`:
  - `LV_IMG_DECLARE` for all 12 sprites (`spr_hand_hour`, `spr_hand_minute`, `spr_hand_chrono_sec`, `spr_hand_sub_min`, `spr_balance_wheel`, `spr_hairspring`, `spr_balance_cock`, `spr_escape_wheel`, `spr_gear_fourth`, `spr_gear_chrono`, `spr_column_wheel`, `spr_chrono_lever`) and `icon_watch_112_112`.
  - Exact `constexpr` layout constants (`WATCH_CENTER_X = 233`, `WATCH_CENTER_Y = 233`, `SUBDIAL_CX = 233`, `SUBDIAL_CY = 128`, `BALANCE_CX = 233`, `BALANCE_CY = 326`, `ESCAPE_CX = 168`, `ESCAPE_CY = 286`, `FOURTH_CX = 138`, `FOURTH_CY = 224`, `COLWHEEL_CX = 233`, `COLWHEEL_CY = 118`, `COLWHEEL_HIT_R = 56`, and each sprite's `W`, `H`, `PIVOT_X`, `PIVOT_Y`, `POS_X`, `POS_Y`).

- [ ] **Step 1: Implement `tools/gen_watch_assets.py`**
  - Use Pillow 4× supersampling (`1864×1864` → `Image.LANCZOS` `466×466`) and Windows serif/italic fonts (`georgia.ttf`, `georgiai.ttf`, `georgiab.ttf`, `timesi.ttf` with clean fallback).
  - **Front dial (`watch_dial_front.jpg`, Baseline JPEG quality=92, 4:2:0, no progressive)**:
    - Off-white enamel `#F8F6F0` with subtle circular bezel shading.
    - 5-ring concentric tachymeter (`R = 228..188 px`, ~8 px spacing):
      - Ring 1 (`#1A1A1A`): `60..180` (`angle = (3600 / v) * 6°` from 12 o'clock)
      - Ring 2 (`#B22222`): `30..60` (`angle = ((3600 / v) - 60) * 6°`)
      - Ring 3 (`#1E4D8C`): `20..30` (`angle = ((3600 / v) - 120) * 6°`)
      - Ring 4 (`#2E6F40`): `15..20` (`angle = ((3600 / v) - 180) * 6°`)
      - Ring 5 (`#9C6B30`): `10.5..15` (`angle = ((3600 / v) - 240) * 6°`)
    - Railway minute track (`R = 182..174 px`, 60 ticks + 1/5s sub-ticks) + 5-min small numerals (`5, 10, 15, 20, 25, 35, 40, 45, 50, 55`).
    - Breguet-style italic serif hour numerals `1..11` at `R = 152 px` (`12` omitted).
    - 12 o'clock 15-min sub-dial at `(233, 128), R = 36 px` with colored 0–1 (black), 1–2 (red), 2–3 (blue), 3–4 (green), 4–5 (ochre) sectors + 15 ticks + `3, 6, 9, 12, 15`.
    - 6 o'clock serif signature (`y = 300..352`): `Ω`, `OMEGA`, `KIRBY BEARD & Co LD.`, `CADRAN`, `BREVETÉ S.G.D.G.`.
  - **Back movement (`watch_movement_back.jpg`, Baseline JPEG quality=92)**:
    - Dark bronze/gunmetal circular case rim + perlage-textured recessed mainplate.
    - Cal.19''' champagne gold/brass bridges (`#C5A059` → `#8C6D32` gradient + bevel highlights) with procedural floral arabesque scrollwork engraving, ruby jewels (`#C81D4E` + highlight), slotted steel screws, satin steel (`#B8BEC4`) fixed chronograph bridges/springs, and blued steel (`#1D4E89`) screws/springs.
    - Recessed circular wells at the balance wheel, escape wheel, fourth wheel, center chrono wheel, and column wheel coordinates so rotating sprites sit naturally in the plate.
  - **Transparent ARGB8888 LVGL 9 C-array sprites (`watch_sprites.c` + `watch_assets_layout.h`)**:
    - Encode as `LV_COLOR_FORMAT_ARGB8888` (B, G, R, A byte order for little-endian LVGL 9) with exact tight bounding boxes to keep total Flash size ~100–220 KB.
    - Front hands (`#102038` blued steel with `#2A4A78` highlight): Breguet moon-tip hour hand, Breguet moon-tip minute hand, ultra-thin chrono seconds hand with counterweight + hub cap, 15-min sub-dial hand.
    - Back mechanical parts: split gold balance wheel with timing screws, blued steel spiral hairspring, engraved balance cock top overlay with center ruby, brass escape wheel, brass fourth wheel, center chronograph wheel, 9-pillar column wheel, satin steel chronograph coupling lever.
  - **Launcher icon (`icon_watch_112_112.c`)**:
    - 112×112 RGB565 (`LV_COLOR_FORMAT_RGB565`) circular miniature of the antique pocket watch on `#000000` background.
  - Include a built-in `--verify` self-check asserting: both JPEGs are 466×466 Baseline (`SOF0`), total asset size `< 450 KB`, all sprites have valid dimensions & non-empty alpha.

- [ ] **Step 2: Run `python tools/gen_watch_assets.py --verify` and confirm output**
  Run: `python f:\Documents\GitHub\photo-orb\tools\gen_watch_assets.py --verify`
  Expected: All assertions pass, prints exact byte sizes of both JPEGs, `watch_sprites.c`, and `icon_watch_112_112.c`.

---

### Task 3: `brookesia_app_watch` Component, Chronograph Engine, 3D Flip & Dual-View UI

**Files:**
- Create: `docs/apps/watch/UI.md`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/CMakeLists.txt`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/esp_brookesia_app_watch.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/esp_brookesia_app_watch.cpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/ui/watch_ui.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_watch/ui/watch_ui.cpp`

**Interfaces:**
- Consumes: `orb_sys.hpp` (`isDisplaySleeping()`), `orb_ui_theme.hpp` (`makeCircleIconBtn`, `ORB_ICON_PLAY`, `ORB_ICON_PAUSE`, `ORB_ICON_REFRESH`, `ORB_ICON_HOME`), `watch_assets_layout.h`, `esp_jpeg_dec.h`.
- Produces: Registered Brookesia plugin `esp_brookesia::apps::WatchApp` (`APP_NAME = "Watch"`).

- [ ] **Step 1: Write `docs/apps/watch/UI.md`**
  Document Front view, Back view, 3D flip gesture/animation, Overlay Dock layout, Chronograph state machine, and lifecycle cleanup per `orb-ui-design` skill.

- [ ] **Step 2: Create `CMakeLists.txt` and `esp_brookesia_app_watch.{hpp,cpp}`**
  - `CMakeLists.txt`: `WHOLE_ARCHIVE`, `EMBED_FILES "assets/watch_dial_front.jpg" "assets/watch_movement_back.jpg"`, `REQUIRES brookesia_core orb_sys espressif__esp_new_jpeg esp_timer`.
  - `WatchApp`: `App::Config` with `HIDE` / `HIDE` / `enable_navigation_gesture = 0`, `icon_watch_112_112`, `ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR`. `run()` starts `WatchUi`, `pause()`/`resume()` forward to `WatchUi`, `back()`/`close()`/`cleanResource()` cleanly call `destroy()` / `notifyCoreClosed()`.

- [ ] **Step 3: Implement `ui/watch_ui.{hpp,cpp}`**
  - **PSRAM JPEG decode**: decode embedded `watch_dial_front.jpg` and `watch_movement_back.jpg` into two 16-byte aligned PSRAM RGB565 buffers (`466*466*2 = 434,312 B` each) on `begin()`, free both in `destroy()` (Review Focus #2).
  - **Persistent chronograph state**: static struct `{ ChronoState state; int64_t start_us; int64_t accumulated_us; int column_notch; }` using `esp_timer_get_time()`, wrapping 15-min register cleanly via `fmod` (Review Focus #3).
  - **View hierarchy (`showView()`)**:
    - `_root` (`466×466`, `#000000`, `LV_RADIUS_CIRCLE`, `LV_OBJ_FLAG_CLIP_CORNER`)
    - `_front_view`: static dial `lv_image` + `_front_sprites_layer` (4 rotated hand `lv_image`s with exact pivots from `watch_assets_layout.h`).
    - `_back_view` (initially `LV_OBJ_FLAG_HIDDEN`): static movement `lv_image` + `_back_sprites_layer` (escape wheel, fourth wheel, center chrono wheel, column wheel, coupling lever, balance wheel, hairspring, static balance cock top overlay).
    - `_flip_shade` (`466×466`, `#000000`, initially hidden, non-clickable).
    - `_overlay` (initially hidden): top elapsed-time pill (`MM:SS.d` + swipe hint `Swipe -> Back` / `<- Dial`) + bottom gradient dock with 3 borderless `46×46 px` (`gap = 18 px`) Lucide icon buttons (`Play/Pause`, `Reset`, `Home`), 5s auto-hide timer.
  - **Touch gesture & 350ms 3D horizontal flip**:
    - Track `PRESSED` / `PRESSING` / `RELEASED` on `_root` (ignoring events while `_flipping == true`, Review Focus #1).
    - Front + right swipe (`dx >= 60`, `|dx| > |dy|*1.4`) → flip to Back; Back + left swipe (`dx <= -60`, `|dx| > |dy|*1.4`) → flip to Front.
    - Flip animation (`350 ms`, `lv_anim` on dummy/progress `0..1000`): hide active sprite layer, shrink outgoing static `lv_image` `scale_x` `256 -> 8` & raise `_flip_shade` opa `0 -> 170` (`0..500`), swap `_front_view` / `_back_view` at `500`, expand incoming static `lv_image` `scale_x` `8 -> 256` & lower `_flip_shade` opa `170 -> 0` (`500..1000`), restore sprite layer & `scale_x = 256` & `lv_obj_invalidate(_root)` on completion.
    - Tap (`|dx|<18 && |dy|<18`): if overlay visible → hide overlay; else if Back view and within `COLWHEEL_HIT_R` of `(COLWHEEL_CX, COLWHEEL_CY)` → advance chronograph 1 step (`STOPPED_ZERO -> RUNNING -> PAUSED -> STOPPED_ZERO`); else → toggle overlay.
  - **30fps animation timer (`33 ms`)**:
    - Skip updates when `orb_sys::isDisplaySleeping()` or `_flipping`.
    - Front: compute local time safely (Review Focus #5) and update hour/minute/chrono-sec/sub-min rotations.
    - Back: 2.5Hz sinusoidal balance wheel (`±1350` tenth-deg), subtle hairspring scale oscillation (`240..272`), 5Hz stepped escape wheel (`+12°` every 200ms), continuous fourth wheel, center chrono wheel (rotates only while `RUNNING`), and eased column wheel (`+40°/notch`) + coupling lever pivot.
  - **Cleanup**: `destroy()` deletes all `lv_anim` on `_root`, deletes `lv_timer`s, deletes `_root`, frees both PSRAM buffers, and nulls all pointers.

---

### Task 4: ESP-IDF v5.5.6 Build Verification & Workspace Reflection

**Files:**
- Modify: `AGENTS.md` (append Lessons Learned entry)

- [ ] **Step 1: Reconfigure & build firmware with ESP-IDF v5.5.6**
  Run `idf.py build` in `examples/esp-idf/03_esp-brookesia` (making sure `CONFIG_RTC_CLK_SRC_INT_8MD256=y` is active in `sdkconfig`).
  Expected: 0 compile/link errors; report exact `esp-brookesia.bin` size and free space in the 6 MB `factory` partition.

- [ ] **Step 2: Verify symbol registration & clock config in build output**
  Check `sdkconfig` confirms `CONFIG_RTC_CLK_SRC_INT_8MD256=y` and `build/esp-brookesia.map` includes `WatchApp` and both embedded JPEGs.

- [ ] **Step 3: Update `AGENTS.md` Lessons Learned**
  Document the 2×2 launcher layout, `INT_8MD256` + SNTP + NVS sleep-resilient clock architecture, and `brookesia_app_watch` hybrid asset + 3D flip design.
