# AlphaView Overlay & Capture Gallery Implementation Plan

**Goal:** Add live-view alignment overlay (Ghost alpha blend + Sobel Edge highlight, configurable in Settings), automatic LittleFS capture saving on PWR shutter release (`/littlefs/alphaview/`), a dedicated AlphaView gallery view (`VIEW_GALLERY`) with tap-to-set-reference and delete, and a 1-row 5-button dock (`OSD`, `OVL`, `Gallery`, `Settings`, `Home`) with `Frames` folded under `OSD`.

**Architecture:**
- `storage/alphaview_gallery.hpp/.cpp`: Standalone LittleFS manager for `/littlefs/alphaview/` only (never touches `/littlefs/photos/`).
- `pipeline/liveview_decoder.hpp/.cpp`: Precomputes PSRAM `466x466` RGB565 reference image and `466x466` 8-bit Sobel edge magnitude map on reference load; composites Ghost (25/50/75%) or Edge (Low/Mid/High threshold, Yellow/Red/Cyan/White) inline during Core 1 resize loop, plus helper to decode a gallery JPEG into a 466x466 preview buffer.
- `pipeline/alphaview_controller.hpp/.cpp`: Auto-saves PostView JPEG (or fallback latest LiveView JPEG) on PWR shutter release; manages overlay settings + NVS persistence (`ovl_mode`, `ovl_opa`, `ovl_eth`, `ovl_ecol`); exposes reference load/clear/toggle APIs.
- `ui/alphaview_ui.hpp/.cpp`: 1-row 5-button dock (`OSD`, `OVL`, `Gallery`, `Settings`, `Home`), `Frames` gated by `osd_on && frames_on`, new `VIEW_GALLERY` with prev/next/tap-to-set/Clear/Delete+confirm modal, and `VIEW_SETTINGS` overlay controls.

```mermaid
graph TD
    PWR[PWR Short Press] --> CTRL[AlphaViewController / Core 0]
    CTRL -->|Save PostView or LV JPEG| GAL[AlphaViewGallery /littlefs/alphaview]
    UI[AlphaViewUi / LVGL] -->|List / Preview / Delete| GAL
    UI -->|Tap photo -> Set Ref| CTRL
    CTRL -->|Load Ref RGB565 + Sobel Edge| DEC[LiveViewDecoder / Core 1]
    CTRL -->|Live JPEG| DEC
    DEC -->|466x466 RGB565 + Overlay| UI
```

**Tech Stack:** ESP-IDF v5.5.6, ESP32-S3, LVGL 9, `espressif/esp_new_jpeg`, `joltwallet/littlefs`, NVS.

**Spec:** [2026-12-15-alphaview-overlay-gallery-design.md](file:///f:/Documents/GitHub/photo-orb/docs/superpowers/specs/2026-12-15-alphaview-overlay-gallery-design.md)

## Global Constraints
- Edit only inside `components/brookesia_app_alphaview/` and `docs/` / `AGENTS.md`.
- Never access `/littlefs/photos/` from AlphaView; only use `/littlefs/alphaview/`.
- Never add a launcher icon; `VIEW_GALLERY` is strictly an internal AlphaView view.
- Use only enabled Montserrat fonts (`10, 12, 16, 18, 20`, NOT `14`).
- Keep all large buffers (RGB565 frames, edge map, preview buffer) in PSRAM (`MALLOC_CAP_SPIRAM`) and release on `destroy()` / `stop()`.
- Enforce `DESIGN_SYSTEM.md` v2 (`border_width = 0` except reticles, `showView()` exclusive visibility, full-screen `#000000` background).
- Build with `idf.py build` and confirm 0 errors and comfortable `factory` partition headroom; never run `idf.py flash`.

---

### Task 1: AlphaView Gallery Storage (`storage/alphaview_gallery.hpp/.cpp`)
- Add `joltwallet__littlefs` to `components/brookesia_app_alphaview/CMakeLists.txt` and register `storage/alphaview_gallery.cpp`.
- Implement `AlphaViewGallery`:
  - `ensureMounted()`: checks `esp_littlefs_mounted("storage")`, mounts `/littlefs` if needed, ensures `/littlefs/alphaview` directory exists.
  - `listPhotos()`: scans `/littlefs/alphaview` for `av_*.jpg`, sorts descending (newest first), returns `std::vector<std::string>` (filenames).
  - `saveJpeg(const uint8_t *data, size_t len, std::string *out_name)`: validates JPEG SOI, enforces max 200 photos and >= 512 KB free space by deleting oldest files first, writes atomically via `.tmp` + `rename()`.
  - `readJpeg(const std::string &name, uint8_t *buf, size_t cap, size_t *out_len)`: reads JPEG into caller PSRAM buffer.
  - `deletePhoto(const std::string &name)`: unlinks `/littlefs/alphaview/<name>`.

### Task 2: Core 1 Overlay & Preview Decoder (`pipeline/liveview_decoder.hpp/.cpp`)
- Add `OverlayConfig` (`enabled`, `mode` Ghost/Edge, `opacity_idx` 0..2, `edge_thresh_idx` 0..2, `edge_color_idx` 0..3).
- Add PSRAM `_ref_rgb565` (466x466x2) and `_ref_edge` (466x466x1) with mutex `_ref_mux`.
- Implement `setReferenceJpeg(data, len)`: decodes arbitrary WxH JPEG, 1:1 center-crops & scales to `_ref_rgb565`, computes 3x3 Sobel gradient magnitude `|Gx|+|Gy|` into `_ref_edge`.
- Implement `clearReference()`, `hasReference()`, `setOverlayConfig(const OverlayConfig &)`.
- Update `decodeAndCropTo466(...)` resize loop to composite Ghost (25%/50%/75% bit-shift RGB565 blend) or Edge (`_ref_edge >= thresh` -> Yellow `0xFE62` / Red `0xF228` / Cyan `0x3DF9` / White `0xFFFF`).
- Implement `decodeJpegToSquare466(jpeg, len, dst_rgb565)` standalone helper for `VIEW_GALLERY` preview.

### Task 3: Controller Auto-Save & Overlay State (`pipeline/alphaview_controller.hpp/.cpp`)
- Extend `AlphaViewPrefs` with `ovl_mode`, `ovl_opacity`, `ovl_edge_th`, `ovl_edge_col` and persist in NVS `"alphaview"`.
- Track session overlay runtime state: `ovl_enabled` (default `false`), `ref_filename` (empty until chosen).
- In `ptpTaskLoop()`:
  - Keep a small PSRAM copy of the most recent valid LiveView JPEG for fallback.
  - On PWR shutter release: save PostView JPEG to `AlphaViewGallery` if received, otherwise save fallback LiveView JPEG.
- Expose controller methods: `setOverlayEnabled`, `setOverlayMode`, `setOverlayOpacity`, `setOverlayEdgeThresh`, `setOverlayEdgeColor`, `selectReferencePhoto(name)`, `clearReferencePhoto()`, `isOverlayEnabled()`, `hasReferencePhoto()`, `referencePhotoName()`.

### Task 4: UI — 5-Button Dock, `VIEW_GALLERY`, and `VIEW_SETTINGS` (`ui/alphaview_ui.hpp/.cpp`)
- Update `updateReticles()`: show reticles only when `_ctrl.prefs().osd_on && _ctrl.prefs().frames_on && !snap.postview_active`.
- Update `VIEW_LIVE` dock to 1-row 5 buttons at `y = 386` (`width = 300`, `pad_column = 12`): `[OSD]`, `[OVL]`, `[Gallery]`, `[Settings]`, `[Home]`.
  - Clicking `OVL`: if no reference set, open `VIEW_GALLERY`; else toggle overlay ON/OFF.
- Add `ViewId::GALLERY` (`_v_gallery`):
  - Fullscreen `466x466` preview `lv_image` backed by PSRAM buffer (allocated on entering gallery or on UI begin, freed on destroy).
  - Top counter (`1 / N` + optional `"REF"` badge when current photo is active reference).
  - Center tap on photo: calls `_ctrl.selectReferencePhoto(cur)` (enables overlay) and returns to `VIEW_LIVE` (or `VIEW_CONNECT` if not streaming).
  - Left/right circular buttons (`<` / `>`) for navigation.
  - Bottom bar: `[Back]`, `[Clear]` (clears reference if set), `[Delete]` (opens confirmation modal `"Delete photo?"` with `[X]` / `[Check]`, deletes file, clears reference if matching, refreshes list).
- Update `VIEW_SETTINGS`:
  - Keep `OSD` & `Frames` toggles (with `Frames` clearly paired under Display).
  - Add **Overlay** card: `Mode` (`Ghost` / `Edge`), `Ghost Opacity` (`25%` / `50%` / `75%`), `Edge Thresh` (`Low` / `Mid` / `High`), `Edge Color` (`Yel` / `Red` / `Cyn` / `Wht`), plus `Gallery` & `Clear Ref` buttons.

### Task 5: Build Verification & Doc Sync
- Run `idf.py build` in `examples/esp-idf/03_esp-brookesia` and verify 0 errors and binary size.
- Sync `docs/apps/alphaview/DESIGN.md`, `docs/apps/alphaview/UI.md`, and `AGENTS.md` reflection log.
