# AlphaView Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add the **AlphaView** Brookesia app (`components/brookesia_app_alphaview/`) to display Sony α9III live view (1:1 fisheye center-crop on 466×466 circular AMOLED), OSD telemetry, LVGL AF/Face/Tracking reticle overlays, PWR-button short-press shutter release, and post-shot review over Wi-Fi PTP-IP.

**Architecture:** Core 0 runs the Wi-Fi PTP-IP client (`SSDP` discovery + `TCP 15740` Command/Event sockets, Sony PTP 2/3 handshake, 33ms-paced `GetObject 0xFFFFC002`, 500ms `0x9209` OSD polling, `0x9207` shutter release, and `0xFFFFC001`/`0xFFFFC003` post-view). Core 1 decodes incoming Baseline JPEGs via `espressif/esp_new_jpeg` into PSRAM, center-crops `S = min(W, H)` to `466×466` RGB565 double buffers, and maps `FocalFrameInfo` boxes into 466×466 coordinates. The LVGL task atomically swaps the `lv_image` buffer and updates a pre-allocated pool of 16 LVGL reticle widgets in the same render tick, while polling `GPIO3` (`SYS_OUT` PWR button) for short-press shutter triggers.

**Architecture Diagram:**

```mermaid
graph TD
    subgraph "Core 0: Network (av_ptp_task)"
        SSDP[SSDP Discovery<br/>UDP 239.255.255.250:1900] --> PTP[SonyPtpClient<br/>TCP 15740 Cmd/Evt]
        PTP --> LVP[LiveViewParser<br/>JPEG + FocalFrameInfo]
        PTP --> PRP[SonyPropParser<br/>0x9209 OSD Props]
    end
    subgraph "Core 1: Decode (av_dec_task)"
        LVP -->|Latest-frame PSRAM mailbox| DEC[LiveViewDecoder<br/>esp_new_jpeg + 1:1 Crop/Scale]
        DEC -->|PSRAM RGB565 466x466 x2<br/>+ Mapped ScreenRect[16]| SNAP[UiSnapshot Mutex]
    end
    subgraph "LVGL Task (AlphaViewUi)"
        SNAP -->|30ms lv_timer atomic sync| IMG[lv_image 466x466]
        SNAP --> RET[16x LVGL Reticle Pool]
        PRP --> OSD[Curved-Safe OSD Pills]
        GPIO3[GPIO3 PWR Short-Press] -->|requestShutter| PTP
    end
```

**Tech Stack:** ESP-IDF v5.5.6 (`esp32s3`), FreeRTOS, LWIP BSD sockets, `espressif/esp_new_jpeg`, LVGL 9, ESP-Brookesia (`brookesia_core` untouched), `orb_sys` (Wi-Fi STA, v2 UI theme, power-save inhibit), NVS (`"alphaview"` namespace).

**Spec:** [docs/apps/alphaview/DESIGN.md](file:///f:/Documents/GitHub/photo-orb/docs/apps/alphaview/DESIGN.md)

## Global Constraints

- **Allowed edit scope**: `docs/apps/alphaview/`, `AGENTS.md`, `tools/`, `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/`, and minimal gateway-IP helper in `components/orb_sys/`. Never modify `components/brookesia_core/`, `main/CMakeLists.txt`, or `main/idf_component.yml`.
- **Memory discipline**: All large buffers (PTP RX 256KB, decode intermediate RGB565, 2× `466×466×2` RGB565 display slots) MUST use `MALLOC_CAP_SPIRAM` and MUST be freed in `close()` / `cleanResource()`.
- **LVGL & UI rules**: `status_bar_visual_mode = HIDE`, `navigation_bar_visual_mode = HIDE`, `enable_navigation_gesture = 0`. Exclusive `showView(ViewId)` with `LV_OBJ_FLAG_HIDDEN`. Standard containers/cards/buttons use `border_width = 0`; ONLY the 16 pre-allocated viewfinder reticle widgets use `border_width = 2, radius = 4, bg_opa = LV_OPA_TRANSP`. All on-device strings are ASCII (English).
- **Wi-Fi isolation**: Camera Wi-Fi credentials (`cam_ssid`, `cam_pass`, `cam_ip`) live in private NVS namespace `"alphaview"`. On exit (`Home`), send `CloseSession(0x1003)`, close sockets, call `orb_sys::setPowerSaveInhibit(false)`, and `orb_sys::wifiStaDisconnect()`.
- **Build & Flash**: Must pass `idf.py build` with 0 errors and fit inside the 6 MB `factory` partition. Never run `idf.py flash` or `idf.py monitor` without explicit user permission.

## Review Focus

1. **Truncated or malformed `LiveView Dataset` / `FocalFrameInfo` payload** (e.g., offset + size > buffer length, zero denominator, or > 16 frames): parser must safely reject/clamp without out-of-bounds reads or division by zero.
2. **Sony `0x9209` variable-length `DevicePropDesc` with unknown DataType or unsupported property**: parser must abort cleanly on unknown DataType instead of misaligning subsequent reads, and keep previously valid OSD fields intact.
3. **1:1 center-crop coordinate edge cases** (frame partially or fully outside the central square of a 3:2 image, or portrait `H > W` image): `mapFrameToSquare466()` must clip cleanly to `[0, 466]` and hide off-screen or `< 4 px` frames.
4. **PWR button long-press (> 800 ms for AXP2101 hardware power-off) vs short-press (30..800 ms)**: `GPIO3` debounce state machine must never fire a shutter release when held >= 800 ms or while disconnected.
5. **Mid-stream Wi-Fi drop or `Access_Denied (0x200F)` / 0-byte `GetObject` burst**: Core 0 must never deadlock on blocking sockets (`SO_RCVTIMEO` / `SO_SNDTIMEO` enforced) and must transition cleanly back to `VIEW_CONNECT` with a readable error and working `Connect` / `Home` buttons.

---

### Task 1: `orb_sys` Gateway IP Helper, UI Spec, Launcher Icon & Component Skeleton

**Files:**
- Modify: `examples/esp-idf/03_esp-brookesia/components/orb_sys/include/orb_sys.hpp:58-66`
- Modify: `examples/esp-idf/03_esp-brookesia/components/orb_sys/wifi_sta.cpp:48-117,225-260`
- Create: `docs/apps/alphaview/UI.md`
- Create: `tools/gen_alphaview_icon.py`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/assets/icon_alphaview_112_112.c`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/CMakeLists.txt`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/esp_brookesia_app_alphaview.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/esp_brookesia_app_alphaview.cpp`

**Interfaces:**
- Produces:
  - `orb_sys::WifiStaInfo::gw_str[20]` populated from `ev->ip_info.gw` on `IP_EVENT_STA_GOT_IP` (cleared on disconnect).
  - `LV_IMG_DECLARE(icon_alphaview_112_112);` (112×112 RGB565A8).
  - `esp_brookesia::apps::AlphaViewApp` registered via `ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(..., "AlphaView", ...)`.

- [ ] **Step 1: Add `gw_str[20]` to `orb_sys::WifiStaInfo` and populate it in `wifi_sta.cpp`**
  - In `orb_sys.hpp`, add `char gw_str[20];` to `struct WifiStaInfo`.
  - In `wifi_sta.cpp`, store `s_gw_str[20]` on `IP_EVENT_STA_GOT_IP` via `IP2STR(&ev->ip_info.gw)`, clear on disconnect, and copy into `getWifiStaInfo()`.

- [ ] **Step 2: Write `docs/apps/alphaview/UI.md`**
  - Document all views (`VIEW_CONNECT`, `VIEW_LIVE`, `VIEW_SETTINGS`, `VIEW_WIFI_LIST`, `VIEW_WIFI_PASS`, `VIEW_IP_INPUT`), safe-zone coordinates (`y = 36..86` top OSD, `y = 388..424` bottom OSD, `y = 398` 4-button dock), reticle color tokens & `border_width = 2` exception, and PWR button `GPIO3` shutter interaction.

- [ ] **Step 3: Generate `icon_alphaview_112_112.c`**
  - Write `tools/gen_alphaview_icon.py` (using Pillow or pure Python) to generate a 112×112 `LV_COLOR_FORMAT_RGB565A8` C asset (`icon_alphaview_112_112`) featuring a dark circular lens barrel (`#18181B`), concentric Sky Blue (`#38BDF8` / `#0EA5E9`) fisheye optic ring, and subtle viewfinder corner ticks. Run the script to create `assets/icon_alphaview_112_112.c`.

- [ ] **Step 4: Create `brookesia_app_alphaview` CMakeLists and App skeleton**
  - `CMakeLists.txt` with `WHOLE_ARCHIVE` and `REQUIRES brookesia_core orb_sys espressif__esp_new_jpeg esp_wifi esp_netif lwip esp_event nvs_flash esp_timer driver`.
  - `esp_brookesia_app_alphaview.{hpp,cpp}` implementing `AlphaViewApp` (`HIDE` status/nav bar, `enable_navigation_gesture = 0`, `APP_NAME = "AlphaView"`).

- [ ] **Step 5: Verify build**
  - Run `idf.py build` in `examples/esp-idf/03_esp-brookesia` via ESP-IDF v5.5.6 environment. Expected: 0 errors, `AlphaView` component linked.

---

### Task 2: LiveView Dataset, `FocalFrameInfo`, 1:1 Crop Math & `0x9209` Property Parsers

**Files:**
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/liveview_parser.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/liveview_parser.cpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/sony_prop_parser.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/sony_prop_parser.cpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `enum class FrameKind : uint8_t { FOCUS, FACE, TRACKING };`
  - `enum class FrameState : uint8_t { NORMAL, FOCUSED, SELECTED, TARGET };`
  - `struct FocalFrame { FrameKind kind; FrameState state; uint32_t x_num, y_num, w_num, h_num, x_den, y_den; bool center_origin; };`
  - `struct LiveViewFrameView { const uint8_t *jpeg_ptr; size_t jpeg_len; FocalFrame frames[16]; uint8_t frame_count; };`
  - `bool parseLiveViewDataset(const uint8_t *buf, size_t len, LiveViewFrameView &out);`
  - `struct ScreenRect { int16_t x, y, w, h; FrameKind kind; FrameState state; bool visible; };`
  - `bool mapFrameToSquare466(const FocalFrame &f, int src_w, int src_h, ScreenRect &out);`
  - `struct CameraOsdState { ... };` (valid flags + SS, F-Number, ISO, EV, Battery%, BatteryLevel, RemainShots, AfStatus, FocusMode, FocusArea, ExpMode, Wb, LiveViewStatus, ObjectInMemory, LiveViewQuality).
  - `bool parseSonyExtDeviceProps(const uint8_t *buf, size_t len, CameraOsdState &state);`
  - Formatting helpers: `formatShutter()`, `formatAperture()`, `formatIso()`, `formatEv()`, `formatFocusMode()`, `formatExpMode()`, `formatWb()`.

- [ ] **Step 1: Implement `ptp/liveview_parser.{hpp,cpp}`**
  - Parse Sony LiveView Dataset header (little-endian `u32` `lv_offset`, `lv_size`, `ff_offset`, `ff_size`) with strict bounds checks (`offset + size <= len`, JPEG SOI `0xFF 0xD8` check).
  - Parse `FocalFrameInfo` blocks (`FocusFrame`, `FaceFrame`, `TrackingFrame`), handling `X_Denominator` / `Y_Denominator` == 0 safely and capping at 16 frames.
  - Implement `mapFrameToSquare466()` for `S = min(src_w, src_h)`, `crop_x = (src_w - S) / 2`, `crop_y = (src_h - S) / 2`, scale `466.0f / S`, clipping to `[0, 466]`, hiding boxes outside or `< 4 px`.

- [ ] **Step 2: Implement `ptp/sony_prop_parser.{hpp,cpp}`**
  - Parse `SDIO_GetAllExtDevicePropInfo` (`0x9209`) binary stream: supports 8-byte count header (`uint64_t` count, Sony PTP 2/3) with safe DataType-based field skipping (`INT8/UINT8=1`, `INT16/UINT16=2`, `INT32/UINT32=4`, `INT64/UINT64=8`, `STR` length-prefixed UTF-16LE, arrays `u32 count * elem`, and `FormFlag` 0/1/2 skipping).
  - Extract all 14 target properties (`0xD20D`, `0x5007`, `0xD21E`, `0xD023`, `0x5010`, `0xD218`, `0xD20E`, `0xD249`, `0xD213`, `0x500A`, `0xD22C`, `0x500E`, `0x5005`, `0xD221`, `0xD215`, `0xD26A`) into `CameraOsdState` without clobbering existing fields during diff updates.
  - Implement ASCII formatting helpers for OSD pills.

- [ ] **Step 3: Add new `.cpp` files to `CMakeLists.txt` and verify build**
  - Run `idf.py build`. Expected: 0 errors, 0 warnings in `ptp/`.

---

### Task 3: SSDP Discovery, PTP-IP Transport & Sony PTP 2/3 Client

**Files:**
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/ssdp_discovery.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/ssdp_discovery.cpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/ptpip_transport.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/ptpip_transport.cpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/sony_ptp_client.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ptp/sony_ptp_client.cpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/CMakeLists.txt`

**Interfaces:**
- Consumes: `ptp/liveview_parser.hpp`, `ptp/sony_prop_parser.hpp`.
- Produces:
  - `bool discoverSonyCameraIp(char *out_ip, size_t out_ip_len, uint32_t timeout_ms = 2500);`
  - `class PtpIpTransport`: `connect(ip, port=15740, pairing_cb)`, `disconnect()`, `isConnected()`, `transaction(opcode, params, nparams, send_data, send_len, rx_buf, rx_cap, &out_rx_len, &out_resp)`.
  - `class SonyPtpClient`: `connect(ip, pairing_cb, err_buf, err_len)`, `disconnect()`, `isConnected()`, `fetchLiveView(rx_buf, rx_cap, &out_len, &out_resp)`, `pollDeviceProps(bool diff_only, rx_buf, rx_cap, CameraOsdState &state)`, `triggerShutterRelease()`, `fetchPostViewImage(rx_buf, rx_cap, &out_len)`, `setLiveViewQuality(uint8_t val)`.

- [ ] **Step 1: Implement `ptp/ssdp_discovery.{hpp,cpp}`**
  - Send UDP `M-SEARCH` to `239.255.255.250:1900` with `ST: urn:schemas-sony-com:service:DigitalImaging:1` (also fallback check for `schemas-sony-com` / `Sony` in response). Parse sender IPv4 or `LOCATION: http://<ip>:...` within `timeout_ms`.

- [ ] **Step 2: Implement `ptp/ptpip_transport.{hpp,cpp}`**
  - Open TCP Command socket to `<ip>:15740` with `TCP_NODELAY` and `SO_RCVTIMEO`/`SO_SNDTIMEO` (connect timeout 3s, pairing ACK timeout 20s, normal op timeout 2.5s).
  - Send `Init_Command_Request` (fixed 16-byte GUID, UTF-16LE `"AlphaView\0"`, protocol `0x00010000`), invoke `pairing_cb` while waiting if needed, parse `Init_Command_Ack` (`connection_number`).
  - Open TCP Event socket to `<ip>:15740`, send `Init_Event_Request(connection_number)`, read `Init_Event_Ack`.
  - Implement `transaction()` supporting both data-in (`Start_Data` → `Data`* → `End_Data` → `Operation_Response`) and data-out (`Operation_Request` → `Start_Data` → `End_Data` → `Operation_Response`) with strict `rx_cap` bounds check.

- [ ] **Step 3: Implement `ptp/sony_ptp_client.{hpp,cpp}`**
  - Handshake: `OpenSession(0x1002, [1])` → `SDIO_Connect(0x9201, [1,0,0])` → `SDIO_Connect(0x9201, [2,0,0])` → `SDIO_GetExtDeviceInfo(0x9202, [0x012C, 0x00000001])` (up to 5 retries on 0-byte data with 150ms delay) → `SDIO_Connect(0x9201, [3,0,0])`.
  - LiveView prep: `SDIO_GetAllExtDevicePropInfo(0x9209, [0, 0x00000001])` (verify `0xD221 == 1`, retry briefly if camera is still enabling LV) → `GetObjectInfo(0x1008, [0xFFFFC002])` once.
  - `fetchLiveView()`: `GetObject(0x1009, [0xFFFFC002])`.
  - `triggerShutterRelease()`: `SDIO_ControlDevice(0x9207, [0xD2C1])` data `u16(2)` → 80ms → `SDIO_ControlDevice(0x9207, [0xD2C2])` data `u16(2)` → 100ms → `0xD2C2` data `u16(1)` → `0xD2C1` data `u16(1)`.
  - `fetchPostViewImage()`: try `GetObject(0x1009, [0xFFFFC001])`, fallback `0xFFFFC003`.
  - `setLiveViewQuality(uint8_t val)`: `SDIO_SetExtDevicePropValue(0x9205, [0xD26A])` data `u8(val)` (or `u16`).
  - `disconnect()`: send `CloseSession(0x1003)` then close transport.

- [ ] **Step 4: Register sources in `CMakeLists.txt` and verify build**
  - Run `idf.py build`. Expected: 0 errors.

---

### Task 4: Dual-Core Pipeline (`LiveViewDecoder` & `AlphaViewController`)

**Files:**
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/pipeline/liveview_decoder.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/pipeline/liveview_decoder.cpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/pipeline/alphaview_controller.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/pipeline/alphaview_controller.cpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/CMakeLists.txt`

**Interfaces:**
- Consumes: `ptp/sony_ptp_client.hpp`, `ptp/ssdp_discovery.hpp`, `orb_sys.hpp`.
- Produces:
  - `class LiveViewDecoder`: `allocBuffers()`, `releaseBuffers()`, `decodeAndCropTo466(jpeg, len, frames, nframes, &out_slot_ptr, out_rects, &out_rect_cnt, &out_src_w, &out_src_h)`.
  - `struct AlphaViewPrefs { char cam_ssid[33]; char cam_pass[65]; char cam_ip[20]; bool osd_on; bool frames_on; uint8_t lv_quality; };`
  - `enum class ConnPhase : uint8_t { IDLE, WIFI_CONNECTING, DISCOVERING, PAIRING, HANDSHAKING, STREAMING, ERROR };`
  - `struct UiSnapshot { ConnPhase phase; char status_msg[96]; char active_ip[20]; const uint8_t *frame_buf; uint32_t frame_seq; ScreenRect rects[16]; uint8_t rect_cnt; CameraOsdState osd; uint16_t src_w, src_h; float fps; bool postview_active; uint32_t shutter_flash_seq; };`
  - `class AlphaViewController`: `loadPrefs()`, `savePrefs()`, `start()`, `stop()`, `reconnect()`, `requestShutter()`, `dismissPostView()`, `setOsdEnabled(bool)`, `setFramesEnabled(bool)`, `setManualIp(const char*)`, `setCameraWifi(const char*, const char*)`, `setLiveViewQuality(uint8_t)`, `getSnapshot(UiSnapshot&)`.

- [ ] **Step 1: Implement `pipeline/liveview_decoder.{hpp,cpp}`**
  - Allocate 2× `466×466×2` (16B aligned) PSRAM display slots and resizable PSRAM decode buffer.
  - Decode JPEG via `espressif/esp_new_jpeg` (`JPEG_PIXEL_FORMAT_RGB565_LE`).
  - Fast fixed-point nearest-neighbor 1:1 center-crop (`S = min(W, H)`, `crop_x = (W - S)/2`, `crop_y = (H - S)/2`) into inactive `466×466` slot, plus `mapFrameToSquare466()` for all input frames.

- [ ] **Step 2: Implement `pipeline/alphaview_controller.{hpp,cpp}`**
  - Private NVS `"alphaview"` load/save.
  - Core 0 task (`av_ptp_task`, stack 8192, prio 4, core 0): Wi-Fi connect → SSDP (2.5s) → fallback saved `cam_ip` / `gw_str` → `SonyPtpClient::connect()` → 33ms-paced `GetObject` loop + `0x200F` retry + 500ms `0x9209` diff poll + shutter request execution & `0xD215` post-view fetch (2s hold, dismissible).
  - Core 1 task (`av_dec_task`, stack 6144, prio 3, core 1): waits on notification, decodes latest PSRAM JPEG mailbox frame, updates `UiSnapshot` under mutex.
  - `stop()`: signals stop flag, disconnects sockets to unblock any I/O, joins both tasks cleanly, releases all PSRAM buffers, calls `orb_sys::setPowerSaveInhibit(false)` and `orb_sys::wifiStaDisconnect()`.

- [ ] **Step 3: Add to `CMakeLists.txt` and verify build**
  - Run `idf.py build`. Expected: 0 errors.

---

### Task 5: `AlphaViewUi` (LVGL Views, 16-Widget Reticle Pool, OSD, PWR GPIO3 Shutter & Wi-Fi/IP UI)

**Files:**
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ui/alphaview_ui.hpp`
- Create: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/ui/alphaview_ui.cpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/esp_brookesia_app_alphaview.hpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/esp_brookesia_app_alphaview.cpp`
- Modify: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/CMakeLists.txt`

**Interfaces:**
- Consumes: `pipeline/alphaview_controller.hpp`, `orb_sys.hpp`, `orb_ui_theme.hpp`.
- Produces: `class AlphaViewUi` with `begin(lv_obj_t *screen, ExitCallback on_exit, void *ctx)`, `destroy()`, `onPause()`, `onResume()`, `handleBack()`.

- [ ] **Step 1: Implement `ui/alphaview_ui.{hpp,cpp}`**
  - Exclusive `showView(ViewId)` across `VIEW_CONNECT`, `VIEW_LIVE`, `VIEW_SETTINGS`, `VIEW_WIFI_LIST`, `VIEW_WIFI_PASS`, `VIEW_IP_INPUT`.
  - `VIEW_LIVE`:
    - `466×466` `lv_image` (`LV_COLOR_FORMAT_RGB565`), pre-allocated pool of 16 hollow `lv_obj` reticles (`border_width=2, radius=4, bg_opa=LV_OPA_TRANSP`, colors `#22C55E`/`#F59E0B`/`#38BDF8`/`#E4E4E7`), top/bottom semi-transparent OSD pills (`y=36..86`, `y=388..424`), white shutter-flash overlay, and tap-to-toggle 4-button dock (`OSD`, `Frames`, `Settings`, `Home`, 46×46 circle buttons, gap 14px).
    - 30ms `lv_timer`: atomically updates `_lv_img` + all 16 reticles + OSD pills from `UiSnapshot`; polls `GPIO_NUM_3` (`SYS_OUT`, configured as input, edge-debounced) so a `30..800ms` release while `STREAMING` calls `_ctrl.requestShutter()` (and long-press `>= 800ms` is ignored).
  - `VIEW_CONNECT`: status card, `"Press OK on camera"` pairing guide, `Connect`, `Wi-Fi / IP`, `Home` buttons.
  - `VIEW_SETTINGS`: scrollable (`LV_DIR_VER`, `pad_bottom=76`) camera IP display + `Rescan SSDP`, `Set IP`, `Wi-Fi` picker, `OSD` / `Frames` toggles, `LV Quality` pills (`Low`/`Std`/`High`), camera info (`WB / Focus Area / Res / FPS`), fixed bottom `arrow-left` back button.
  - `VIEW_WIFI_LIST` / `VIEW_WIFI_PASS` (self-contained `lv_keyboard` with `123`/`ABC`/`abc` mode buttons) / `VIEW_IP_INPUT` (custom numeric + `.` keypad).

- [ ] **Step 2: Wire `AlphaViewApp` lifecycle in `esp_brookesia_app_alphaview.{hpp,cpp}`**
  - Connect `run()`, `pause()`, `resume()`, `back()`, `close()`, `cleanResource()` to `AlphaViewUi`. Ensure `destroy()` deletes all `lv_timer`s and stops `AlphaViewController` cleanly.

- [ ] **Step 3: Add `ui/alphaview_ui.cpp` to `CMakeLists.txt` and verify build**
  - Run `idf.py build`. Expected: 0 errors.

---

### Task 6: Final Build Verification, Partition Fit Check & `AGENTS.md` Update

**Files:**
- Modify: `AGENTS.md`

- [ ] **Step 1: Full clean/incremental verification build**
  - Run `C:\esp\v5.5.6\esp-idf\export.ps1; idf.py build` in `examples/esp-idf/03_esp-brookesia`.
  - Verify 0 compile/link errors and check `esp-brookesia.bin` size vs 6 MB (`0x600000`) `factory` partition.

- [ ] **Step 2: Update `AGENTS.md`**
  - Add `AlphaView` doc link (`docs/apps/alphaview/DESIGN.md`, `UI.md`), component entry (`components/brookesia_app_alphaview/`), and design-decision summary (Wi-Fi PTP-IP only, 1:1 fisheye crop, LVGL 16-widget reticle pool, `"alphaview"` private NVS, `GPIO3` PWR short-press shutter).
