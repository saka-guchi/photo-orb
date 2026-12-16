# PhotoOrb Workspace Rules (`AGENTS.md`)

このリポジトリは Waveshare `ESP32-S3-Touch-AMOLED-1.75C` 公式リポジトリのフォーク（作業ブランチ: `feat/photo-orb`）であり、円形 466×466 AMOLED 写真ビューアアプリ **PhotoOrb** を開発するためのワークスペースです。

## 1. 参照ドキュメント

実装・設計変更時は必ず以下のドキュメントを正本として参照してください。

- 共通 UI デザインシステム: [docs/system/DESIGN_SYSTEM.md](docs/system/DESIGN_SYSTEM.md)（全アプリ共通の円形幾何・色・フォント・StatusBar・省電力・LVGL 制約。新規アプリ追加時も必読）
- システムアーキテクチャ設計書: [docs/system/ARCHITECTURE.md](docs/system/ARCHITECTURE.md)（メモリ・Flash・DMA・Brookesia 統合）
- Settings アプリ UI 仕様書: [docs/apps/settings/UI.md](docs/apps/settings/UI.md)
- Photo アプリ 機能仕様書: [docs/apps/photo/SPEC.md](docs/apps/photo/SPEC.md)（HTTP API・`PORB`・Web アップローダー）
- Photo アプリ UI 仕様書: [docs/apps/photo/UI.md](docs/apps/photo/UI.md)（実機 LVGL 画面・状態遷移）
- Watch アプリ 設計・UI 仕様書: [docs/apps/watch/DESIGN.md](docs/apps/watch/DESIGN.md) / [docs/apps/watch/UI.md](docs/apps/watch/UI.md)（懐中時計・Cal.19'''・3D フリップ）
- AlphaView アプリ 設計・UI・接続手順書・実機プロパティ一覧: [docs/apps/alphaview/DESIGN.md](docs/apps/alphaview/DESIGN.md) / [docs/apps/alphaview/UI.md](docs/apps/alphaview/UI.md) / [docs/apps/alphaview/SETUP_GUIDE.md](docs/apps/alphaview/SETUP_GUIDE.md) / [docs/apps/alphaview/A9M3_PTP_PROPERTIES.md](docs/apps/alphaview/A9M3_PTP_PROPERTIES.md)（Sony α9III Wi-Fi PTP-IP ライブビュー・1:1 魚眼クロップ・OSD・AF/顔枠・PWR 短押しレリーズ）
- 実機レス検証ハーネス: [tools/uploader-mock/README.md](tools/uploader-mock/README.md)

> UI 設計・改修時はワークスペーススキル `.agents/skills/orb-ui-design/SKILL.md`（Progressive Disclosure）も併用すること。

## 2. 編集許可範囲と Upstream マージ方針

将来の Waveshare 公式リポジトリ（`origin/main`）からの upstream マージ時のコンフリクトを最小化するため、編集範囲を厳格に制限します。

- **編集許可ディレクトリ / ファイル**:
  - `AGENTS.md`（本ファイル）
  - `photo-orb.code-workspace`（VS Code マルチ・ルート・ワークスペース設定）
  - `.agents/`（Antigravity ワークスペーススキル）
  - `docs/system/`
  - `docs/apps/`
  - `tools/`
  - `examples/esp-idf/03_esp-brookesia/`
- **編集禁止領域（原則として一切触らない）**:
  - 他のサンプル群（`examples/esp-idf/01_*`, `02_*`, `04_*`, `05_*` および `examples/arduino/`）
  - `firmware/`
  - `hardware/`
- **`examples/esp-idf/03_esp-brookesia/` 内の分離ルール**:
  - `components/brookesia_core/`・`main/CMakeLists.txt`・`main/idf_component.yml` は **変更しない**。
  - 不要なサンプルアプリ（`components/brookesia_app_squareline_demo/`）はディレクトリごと削除し、`examples/esp-idf/03_esp-brookesia/CMakeLists.txt` は無改変（`EXCLUDE_COMPONENTS` なし）に戻すことでビルドおよびランチャーから除外する。
  - 新規機能は独立コンポーネントとして `examples/esp-idf/03_esp-brookesia/components/` 配下に隔離し、アプリは `ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR` + `WHOLE_ARCHIVE` により `initAppFromRegistry()` へ自動登録させる:
    - `components/brookesia_app_photo/`: Photo アプリ本体（閲覧・転送・LittleFS・JPEG デコード）
    - `components/brookesia_app_settings/`: 466×466 円形最適化 Setting アプリ（v1 軽量実用セット）
    - `components/brookesia_app_watch/`: アンティーク懐中時計アプリ（OMEGA Chronotachymètre / Cal.19''' 表裏 3D フリップ・クロノグラフ）
    - `components/brookesia_app_alphaview/`: Sony α9III Wi-Fi（PTP-IP）ライブビューアプリ（1:1 魚眼クロップ・OSD・LVGL 16 枠レチクル・PWR ボタン短押しレリーズ）
    - `components/orb_sys/`: 466×466 円形専用 Stylesheet・AXP2101 バッテリー監視・Wi-Fi/時計/SNTP 時刻同期・ステータスバー更新の共通サービス
  - 依存コンポーネント追加（例: `joltwallet/littlefs`）も `components/brookesia_app_photo/idf_component.yml` 内に閉じる。
  - 既存ファイルの変更は原則として `partitions.csv`・`sdkconfig.defaults`・`main/main.cpp`（円形 Stylesheet 適用とシステムステータス更新開始の最小フックのみ）に留める。

## 3. ビルド検証とフラッシュ制約

- **対象ターゲット / ツールチェーン**: `esp32s3` / **ESP-IDF v5.5.6**（VS Code ESP-IDF 拡張機能 + EIM 環境）。
- **必須ビルド確認**:
  - ファームウェアのソースコード・CMake・パーティション・sdkconfig を変更した後は、必ず `examples/esp-idf/03_esp-brookesia` で `idf.py build`（または VS Code ESP-IDF ビルド）を実行し、**コンパイルエラー 0 件** であることを確認する。
  - ビルド後の `build/esp-brookesia.bin` が `partitions.csv` の `factory` パーティションサイズ（6 MB）に十分収まっていることを確認する。
- **実機フラッシュ禁止（事前確認必須）**:
  - `idf.py flash` / `idf.py monitor` 等の実機書き込みコマンドを **ユーザー確認なしに自動実行しない**。ビルド成功後に結果を報告し、書き込み可否をユーザーへ確認する。
- **BSP / LVGL / USB 自動フラッシュ安全設定の維持**:
  - `examples/esp-idf/03_esp-brookesia/main/main.cpp` の `LVGL_TASK_STACK_SIZE`（40 KB PSRAM スタック）および `sdkconfig.defaults` の PSRAM 設定は削減しない。
  - **USB-Serial/JTAG 通常起動時認識の維持（BOOT モード強制の再発防止）**: `sdkconfig.defaults` で `CONFIG_PM_ENABLE=y` や `CONFIG_FREERTOS_USE_TICKLESS_IDLE=y`（DFS 周波数切替・Tickless Idle）を有効化しないこと（バッテリー駆動中からの USB 後挿し時に Enumeration が失敗し、BOOT モードでないと書き込めなくなるため）。省電力は `esp_light_sleep_start()`（BOOT ボタン手動 Light Sleep）＋自動画面消灯＋IMU パワーダウンで実現し、`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y` を維持する。

## 4. 設計方針とアーキテクチャ原則

1. **32MB Flash パーティション構成**:
   - `nvs` (24 KB) + `phy_init` (4 KB) + `factory` (**6 MB**) + LittleFS `storage` (**24 MB**, マウントポイント `/littlefs`) を基本構成とする。
2. **PC ブラウザ前処理 + ESP32 軽量受信・保存**:
   - 画像クロップ（中央最大正方形フィット）、パン・ズーム（黒余白補完）、外周黒フェード（0%〜100%）、Exif 抽出、466×466 Baseline JPEG エンコードはすべて **PC ブラウザ側 Canvas** で実行する。
   - ESP32 側は SoftAP + `esp_http_server` で `PORB` 単一バイナリフレームを受信・検証し、LittleFS へ原子的書き込み（`.tmp` → `rename()`）を行う。
3. **PSRAM 優先利用・内部 SRAM 保護（`wifi out of ram` 再発防止の鉄則）**:
   - 大容量バッファ（デコード済み 466×466 RGB565 フレーム `434,312 B ≈ 424 KB` × 2 スロット、JPEG 読み込み一時バッファ、Wi-Fi/LWIP 動的バッファ等）は **8 MB Octal PSRAM (`MALLOC_CAP_SPIRAM`)** を優先使用する。
   - **重要（LVGL 9 × `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=512` の罠）**: `LV_USE_CLIB_MALLOC=y` 下では `lv_obj_create()` 等の小規模確保（<= 512 B）は **すべて内部 SRAM を消費** する。Wi-Fi を使用するアプリ（`AlphaView`・`Photo` 等）で `begin()` 時に全サブビュー（Settings・Gallery・Keyboard・Keypad 等）を一括事前生成すると、機能追加のたびに Wi-Fi 初期化前の内部 SRAM が枯渇し **`wifi out of ram`** が再発する。
   - **必須ルール**:
     1. 常駐ビュー（例: `VIEW_CONNECT`, `VIEW_LIVE`）以外のサブビューは **`begin()` で事前生成せず、`showView()` 遷移時に遅延生成（Lazy Build）し、離脱時に `lv_obj_delete_async()` で即破棄してポインタを `nullptr` 化** すること。
     2. ライブビュー HUD の縁取り等に複数 `lv_label` の重ね配置を禁止し、単一 `lv_label` + `LV_EVENT_DRAW_MAIN_BEGIN` を使うこと。
     3. Flash/NVS に触れないワーカータスクのスタックは `xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)` で PSRAM へ逃がし、内部 SRAM スタックタスクを増やさないこと。
   - 既存導入済みの `espressif/esp_new_jpeg` により 466×466 Baseline JPEG を直接 `JPEG_PIXEL_FORMAT_RGB565_LE` へデコードする（16 バイトアライン必須）。
4. **HTML アセットの単一ソース化**:
   - アップローダー UI の正本は `tools/uploader-mock/index.html`（日本語デフォルト・JA/EN 切替対応）とし、実機ファームウェアにはビルド前またはスクリプトで gzip 圧縮（`uploader.html.gz`）して埋め込む（外部 CDN 依存禁止）。

## 5. 確定済み設計判断ログ（Lessons Learned / Design Decisions）

後続セッションが設計ブレや調査のやり直しを防ぐための確定判断記録:

- **2026-12-05 — プラグイン自動登録による非侵襲統合**:
  `main/main.cpp` が `phone->initAppFromRegistry()` を使用しているため、`SquarelineDemo` と同様に `ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR` + `WHOLE_ARCHIVE` を使うことで `main.cpp`・`brookesia_core` 無改変で PhotoOrb を組み込める。
- **2026-12-05 — v1 文字セット（実機 ASCII 限定 / ブラウザ UI 日本語デフォルト）**:
  実機 UI ラベルおよび Exif/メモ表示は v1 では **ASCII 印字可能文字のみ** とし、既存の `LV_FONT_MONTSERRAT_*` を再利用する（日本語 TTF / FreeType 組み込みによる Flash/RAM 圧迫を回避）。一方 PC 側アップローダーの操作 UI 自体は日本語 / 英語対応（**デフォルト日本語**）とし、実機向け Exif/メモ欄への非 ASCII 入力時に警告を表示する。
- **2026-12-05 — Wi-Fi Open AP + 2 桁コード認証**:
  転送モードは接続の手軽さを優先し **Open AP（Wi-Fi パスワードなし、SSID: `PhotoOrb-XXXX`）** とし、HTTP アプリ層で **ランダム 2 桁コード（`00`〜`99`）認証 + セッション トークン (`X-Auth-Token`) + 5 回失敗時 30 秒ロックアウト** を必須とする。
- **2026-12-05 — 完全 466×466 枠なし表示と終了操作**:
  `brookesia_core` の `Manager::processGestureScreenChange()` は `enable_navigation_gesture = 1` の間は下部インジケータバーを強制表示する仕様であるため、PhotoOrb の `App::Config` では `status_bar_visual_mode = HIDE`・`navigation_bar_visual_mode = HIDE`・`flags.enable_navigation_gesture = 0` を設定し完全フルスクリーンを実現する。ランチャーへの終了はタップ重畳メニュー（および 0 枚画面）の `Exit` ボタンから `notifyCoreClosed()` を呼ぶ。
- **2026-12-05 — 32MB Flash 配分とハード制約**:
  現行 `esp-brookesia.bin` がすでに約 2.55 MB（2,670,608 B）あるため、`factory` は 4 MB から **6 MB** へ拡張し、LittleFS `storage` に **24 MB** を割り当てる。なおハードウェアには SD スロットおよび BSP 物理ボタンが存在しない（`BSP_CAPS_SDCARD = 0`, `BSP_CAPS_BUTTONS = 0`）ため、全操作をタッチ UI と HTTP 転送で完結させる。
- **2026-12-05 — 既存サンプル除外とランチャー構成**:
  `brookesia_app_squareline_demo`（ソース・アセット計約 1.66 MB）は upstream マージに備えてファイルは残しつつ、`CMakeLists.txt` の `EXCLUDE_COMPONENTS` でビルド対象から除外する。ランチャーには `PhotoOrb` と `Setting` のみを表示する。
- **2026-12-05 — 466×466 円形カスタム Stylesheet とステータスバー連動**:
  Brookesia デフォルトの左右端配置ステータスバーは円形 466×466 ベゼル外に見切れるため、`brookesia_core` 自体は改変せず `Phone::addStylesheet()` / `activateStylesheet()` により **上部中央 1 クラスタ集約配置（Wi-Fi・時計・バッテリー）** の専用 Stylesheet を適用する。バッテリー残量・充電状態は共有 I2C バス（`bsp_i2c_get_handle()`）経由でオンボード AXP2101 (`0x34`) から取得する。
- **2026-12-05 — Setting アプリ実装方式と共存ライフサイクル**:
  ESP Component Registry の `espressif/brookesia_app_settings` は Brookesia v0.7+/v0.8+ 向けでローカルの `brookesia_core 0.6.0-beta2` と非互換であるため、v1 軽量実用セット（輝度・時刻/12h-24h・AXP2101 バッテリー詳細・Wi-Fi 状態・LittleFS 容量）を備えた独自プラグイン `brookesia_app_settings` を実装する。ランチャーおよび `Setting` 起動中は上部ステータスバーを表示（`SHOW_FIXED`）し、`PhotoOrb` 起動中のみ `HIDE` + `enable_navigation_gesture = 0` で完全全画面表示を行い、終了時にランチャーのステータスバー表示へ自動復帰させる。
- **2026-12-05 — 実装・ESP-IDF v5.5.6 ビルド検証完了と確認ポイント**:
  `photo_orb_sys` / `brookesia_app_photo_orb` / `brookesia_app_settings`（依存 `joltwallet/littlefs 1.20.4`）を組み込み、`esp-brookesia.bin` をビルド確認。`sdkconfig` は `.gitignore` 管理および `sdkconfig.defaults` からの再生成を前提とする。
- **2026-12-05 — アップローダー簡素化と Transfer 全画面不透明化**: `tools/uploader-mock/index.html` に認証カード先頭配置・2 本指ピンチズームを導入。CO5300 上の残像防止のため、モード切替時は `466×466` 不透明背景（`LV_OPA_COVER #000000`）＋`lv_image_set_src(..., nullptr)`＋`lv_obj_move_foreground`＋`lv_obj_invalidate` を徹底。
- **2026-12-06 — 初見 UX・省電力基盤**: `TransferServer` に UDP 53 DNS・HTTP リダイレクト・`POST /api/auth` の壁時計同期、`orb_sys` に NVS 永続化 `sleep_s`（デフォルト `180s`）・ウェイクシールド・低バッテリー 15% 以下 25% 減光を追加。
- **2026-12-06 — LVGL 縞状残像の根本原因特定（SPI DMA SRAM 化）と円形ミニマル UI 全面刷新**:
  - **縞状残像の原因と恒久対策**: Waveshare BSP (`esp32_s3_touch_amoled_1_75c.c`) が `use_psram = true`, `buffer_height = 50` (`46.6 KB × 2`) で LVGL 描画バッファを PSRAM に確保する一方、`esp_lcd_panel_io_spi` が `SPI_TRANS_DMA_USE_PSRAM` を使わないため、`spi_master` がフラッシュ毎に内部 DMA SRAM から `46.6 KB`（ダブルバッファ時 `93.2 KB`）の一時バウンスバッファを動的確保していた。Wi-Fi SoftAP 起動により内部 SRAM が断片化・不足すると交互の 50px ストリップ送信が `ESP_ERR_NO_MEM` でドロップされ、CO5300 GRAM 上に前画面が 50px 縞状に残存した。`main.cpp` の Phone 開始前に `photo_orb_sys::configureInternalDmaDrawBuffers(disp)` を呼び出し、CO5300 rounder（2px 境界）を満たす `24 行 × 466 px × 2 B = 22,368 B`（64B アライン `22,400 B`）× 2 本を `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL` で起動直後に固定確保して `lv_display_set_buffers` へ差し替えることでバウンス動的確保をゼロ化した。
  - **純黒モノトーン円形 UI 刷新**: ランチャー/ステータスバー・`PhotoOrbUi`・`SettingsApp` をすべて純黒（`#000000` / `#121214` / `#1E1E22` / `#27272A` / `#E4E4E7` / 控えめ赤 `#2A1416`）ベースへ統一し、`_overlay_card` や `_transfer_box` 内カードの青い矩形枠線を廃止。`_del_backdrop` 全画面化、`setTransferQrMode()` での URL/状態/容量ラベル排他表示＋`lv_obj_invalidate(_screen)` により QR 切替時の重なりを解消した（ビルド `esp-brookesia.bin`: `0x32c280` / 3,326,592 B、空き 47%）。
- **2026-12-06 — `brookesia_app_squareline_demo` の削除と `CMakeLists.txt` 原状回復**:
  - ユーザー要望に基づき `examples/esp-idf/03_esp-brookesia/components/brookesia_app_squareline_demo/` を削除し、`examples/esp-idf/03_esp-brookesia/CMakeLists.txt` の `set(EXCLUDE_COMPONENTS brookesia_app_squareline_demo)` も削除して upstream ボイラープレートへ戻した。将来の Waveshare upstream マージ時に `brookesia_app_squareline_demo/` 配下で delete/modify コンフリクトが出た場合は「削除維持（`git rm`）」で解決する。
- **2026-12-06 — マルチアプリ前提のドキュメント再構成（`docs/system/` + `docs/apps/`）と UI 仕様書整備**:
  - 今後の猫アプリ等を含む複数アプリ拡張に備え、正本ドキュメントを端末共通（`docs/system/DESIGN_SYSTEM.md`, `ARCHITECTURE.md`）とアプリ別（`docs/apps/settings/UI.md`, `docs/apps/photo/{SPEC,UI}.md`）へ分離した。アプリ名は目標名称 **`Photo`** に統一し、Antigravity 向け段階的開示フックとして `.agents/skills/orb-ui-design/SKILL.md` を追加、`AGENTS.md` は 24 KB ルール上限に収まるインデックス役割へ整理した。
- **2026-12-06 — コンポーネントリネーム（`orb_sys` / `brookesia_app_photo`）と `"Photo"` 表記統一**:
  - `components/photo_orb_sys/` → `components/orb_sys/`（`orb_sys.hpp/.cpp`, `namespace orb_sys`）、`components/brookesia_app_photo_orb/` → `components/brookesia_app_photo/`（`PhotoApp` / `PhotoUi`, `namespace photo_app`, `icon_photo_112_112`, ランチャー/空き画面 `"Photo"`, `Settings` 側 `"Orb v1.0"` / `"Open Photo to mount"`）へ改名した。NVS 名前空間（`"sys_cfg"` / `"photo_orb"`）、SoftAP SSID（`PhotoOrb-XXXX`）、`/api/status` `"device": "PhotoOrb"`、`PORB` フレームは既存互換のため維持。ESP-IDF v5.5.6 クリーンビルド成功（`esp-brookesia.bin`: `3,326,528 B` / `0x32c240`、空き 47%）。
- **2026-12-06 — v2 統合 UI デザインシステム仕様書（Sky Blue・無枠・単一ビュー排他）への刷新**:
  - `DESIGN_SYSTEM.md`・`docs/apps/photo/{UI,SPEC}.md`・`docs/apps/settings/UI.md`・`.agents/skills/orb-ui-design/SKILL.md` を v2 統合 UI 仕様へ刷新した（`#000000` / `#18181B` / `#27272A` / `#0EA5E9`・`#38BDF8`、`border_width = 0`、`>= 46×46 px`・`gap >= 14 px`、Lucide モノクロアイコン主体、4 段階タイポグラフィ、`show_view()` 単一ビュー排他管理）。日本語フォント容量見積り（JIS 第1水準サブセット `0.8〜1.5 MB` で残り Flash `2.83 MB` を圧迫）に基づき実機は **ASCII（英語）固定**・`Language` タイル非搭載を確定し、軽量カスタムフォントは Lucide アイコン群（`~3–5 KB`）と Hero `68 px` 数字（`~6–8 KB`）に限定した。Photo に `Delete All`（確認必須）と外周進捗リング・並列 QR+Code 転送（`368 px`）を追加し、Settings は 2 列グリッド（`304 px`, `145×104 px`, `Wi-Fi` タイル維持）＋ `draft` 保持モーダル（`x`/`check` `48×48 px`）構成へ更新した。
- **2026-12-06 — v2 統合 UI 実機実装（カスタムフォント・`PhotoUi`・`SettingsApp`）とビルド検証**:
  - `tools/gen_orb_fonts.py` を追加し、LVGL 9 4-bpp フォント `orb_font_hero_68.c`（キャップハイト約 62–64px の等幅数字、約 26 KB）と Lucide 準拠モノクロアイコンフォント `orb_font_icons_{16,22}.c`（20 種、計約 7.4 KB）を `components/orb_sys/assets/` へ生成し、`orb_ui_theme.hpp` に共有トークン・無枠ヘルパー・静的グラデーション初期化を集約した。`orb_sys` に `previewBrightness()` / `clearBrightnessPreview()` を追加し、`PhotoStore::deleteAllPhotos()`、`PhotoUi`（`showView()` 単一排他、100ms 周期 `lv_arc` 進捗リング、3 行 Exif、3 ボタン下部ドック、Photo 設定メニュー、削除確認 2 種、赤道帯 368px 並列 QR+Code 転送）、`SettingsApp`（2 列 6 タイル、`LV_DIR_VER` スクロール、`draft` モーダル + `x`/`check`）を実装した。ESP-IDF v5.5.6 ビルド成功（`esp-brookesia.bin`: `3,373,328 B` / `0x337910`、空き 46%、全シンボルリンク確認済み）。なお LVGL 9 の縦スクロール定数は `LV_SCROLL_DIR_VER` ではなく `LV_DIR_VER` であり、`lv_obj_set_style_bg_grad()` へ渡す `lv_grad_dsc_t` は必ず `static` 寿命にすること。
- **2026-12-06 — Add Photos 起動時の内部 SRAM 不足対策とスライドショー外周円 360° 完結**:
  - **内部 SRAM 最適化 (`sdkconfig.defaults`)**: Brookesia + LVGL 9 オブジェクト（154px QR キャンバス等）と `44.8 KB` 内部 DMA 描画バッファ共存時に SoftAP + HTTPD 起動で内部 SRAM が枯渇し、`startTransferMode()` の失敗時フォールバックで設定画面へ戻される事象に対し、`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=512`、`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=32768`、`CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=1`、`CONFIG_ESP_WIFI_STATIC_{RX,TX}_BUFFER_NUM=8`、`CONFIG_ESP_WIFI_RX_BA_WIN=6`、WPA3 SAE 無効化を設定。あわせて `TransferServer::start()` にヒープ計測と `_last_error` を追加し、`PhotoUi::startTransferMode()` 失敗時は無言で画面を閉じず `VIEW_TRANSFER` 上にエラー表示して `Back` 復帰可能とした（`esp-brookesia.bin`: `0x32f6d0` / 3,339,984 B、空き 47%）。
  - **スライドショー外周円の完結**: `onSlideshowTimer` を `50 ms` 周期＋実経過時間ベース（`lv_tick_elaps`、オーバーレイ開閉時の一時停止引継ぎ対応）へ改め、満了時に `lv_arc_set_value(_slide_arc, 1000)`（360°完全閉円）を `120 ms`（`SLIDE_COMPLETE_HOLD_MS`）保持・フラッシュしてから次写真へ遷移する 2 段階制御により 12 時手前の欠けを解消した。
- **2026-12-06 — QMI8658 IMU 写真表現・520×520 視差・日本語サブセット UI 実装と実機調整**:
  - **520×520 視差パイプライン & iOS CNA 対応**: `tools/uploader-mock/index.html`（`uploader.html.gz`: `17,196 B`）と `mock_server.py` を `520×520`（中央 `466×466` 破線窓ガイド＋外周 `27px` 半透明マージン、最外周 `R=260` 黒フェード）へ拡張。上部に iOS CNA 向け Safari 案内＋URL コピーボタンを追加し、CNA 等で無効化される `window.prompt()`/`confirm()` を廃止してインライン編集・削除確認へ置換（メモは専用行表示）。`TransferServer` は DHCP Option 114（`ESP_NETIF_CAPTIVEPORTAL_URI = "http://192.168.4.1/capport"`）＋ RFC 8908 `/capport`（`application/captive+json`）、DNS（`A`/`ANY`→`192.168.4.1`、`AAAA`/`HTTPS`→`NODATA`）、`Host != 192.168.4.1` の `302 Found` を実装。実機 `PhotoDecoder` は `520×520`（PSRAM `540,800 B × 2`）と従来 `466×466` を両対応。
  - **QMI8658 共通サービス & モーション調整 (`orb_sys/qmi8658_imu.cpp`, `PhotoUi`)**: Waveshare 1.75C の実機実装軸は USB 下垂直時に `ax=+1g, ay=0`（`+X=12時`, `+Y=9時`, `+Z=画面表`）のため、時計回り傾斜角は `atan2(ay, ax)`・ジャイロ予測は `-gz * dt` を使用。`s_i2c_mutex` はデュアルコア競合（`xTaskPriorityDisinherit` アサート）防止のためタスク起動前の `ensureMutex()` で必ず事前生成する。`PhotoUi` は ±27px 視差と最大 12°/40ms のイーズアウト回転アニメーション（持ち上げ/平置き両方向）を実装し、ガラス光沢反射・非接触ジェスチャーを削除、`AUTO` 表記を `視差+水平` / `Tilt+Level`＋説明文へ整理。
  - **実機 日本語 / English 切替・BOOT スリープ・外周ダイヤル回転**: `orb_font_jp_{12,16}.c`（292 文字、Montserrat フォールバック）＋ Settings `言語 / Language`、`orb_sys` GPIO 0（40ms デバウンス）全画面 `manual_sleep`（輝度 0＋純黒遮蔽＋タッチ無効＋タイマー停止）、`PhotoUi` 外周リング（`155<=r<=233px`, `>=6°`）ダイヤル回転（水平維持時は減衰復帰、OFF 時は角度保持）を実装。
- **2026-12-07 — Wi-Fi STA 共存 & Google フォト共有アルバム同期実装**:
  - **Wi-Fi STA 共通管理と AP 排他ハンドオフ (`orb_sys/wifi_sta.cpp`)**: STA の 2.4GHz スキャン・接続・切断・NVS 永続化（最大 4 プロファイル `sta_s0..3` / `sta_p0..3` 優先度順＋起動時自動優先接続、`gphoto_url`＋`Kconfig` `CONFIG_ORB_DEFAULT_GPHOTO_URL`）を `orb_sys` に集約。`TransferServer::start()` 前に `wifiStaDisconnect()` を呼ぶことで従来の SoftAP 転送と 100% 共存し、内部 SRAM 不足を防止。自動スリープ抑止は `setPowerSaveInhibit(bool)` に分離。なお LVGL 9 の `lv_keyboard` は `1#`/`ABC`/記号/Backspace キーに `LV_BUTTONMATRIX_CTRL_CHECKED` を付与するため、`LV_PART_ITEMS | LV_STATE_CHECKED` に暗色背景を当てるとグレーアウトに見える点に注意（高コントラスト＋`123`/`ABC`/`abc` 専用切替ボタンを併用）。
  - **TLS ストリーム同期 & Exif 取得 (`brookesia_app_photo/transfer/google_photos_sync.cpp`, `storage/exif_parser.cpp`)**: `sdkconfig.defaults` で `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`（TLS バッファを PSRAM 化）と `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN=y` を有効化。`esp_http_client_perform()` のチャンク受信＋`384 B` スライディングウィンドウで `lh3.googleusercontent.com` URL を抽出し、`=w520-h520-c`＋`Accept: image/jpeg` で `520×520` JPEG を直接ダウンロード。さらに `=d`（オリジナル Exif 保持）に対し、`esp_http_client_perform()` は `HTTP_EVENT_ON_DATA` の戻り値を無視し 302 リダイレクト本文も混入するため、`disable_auto_redirect=true`＋`esp_http_client_open`/`fetch_headers`/手動リダイレクト/`esp_http_client_read` で `Range: bytes=0-131071`（PSRAM 128 KB）のみ確実に読み切って即クローズし、JPEG APP1 / HEIC コンテナからカメラ・レンズ・焦点距離・F値・SS・ISO・撮影日時を抽出（既存同期済みで Exif 未取得の写真も自動バックフィル）。64-bit FNV-1a `source_hash` 重複スキップと `PhotoStore::deleteOldestPhoto()` 自動ローテーション、Web アップローダーの `/api/album-url`（`uploader.html.gz`: `18,353 B`）、Settings Wi-Fi スキャン/パスワード入力、Photo `VIEW_GOOGLE_SYNC` を実装。なお日本語 UI 文言追加時は `tools/gen_orb_fonts.py` の `JP_UI_CHARS` 網羅チェックを必ず行うこと。
- **2026-12-08 — ハードウェア Light Sleep・オンデマンド Wi-Fi・DFS・IMU パワーダウン省電力化**:
  - `sdkconfig.defaults` に `CONFIG_PM_ENABLE=y`・`CONFIG_FREERTOS_USE_TICKLESS_IDLE=y` を追加し、`orb_sys` 起動時に `esp_pm_configure(240/80 MHz)` DFS を有効化。起動時 Wi-Fi 常時接続を廃止し、同期/Settings 使用時のみオンデマンド接続＋終了時即切断とした。
  - BOOT ボタン（GPIO 0）押下時は、`isWifiActive()` なら `lv_layer_top()` 上に **Wi-Fi 切断 Caution モーダル（`×` Cancel / `✓` Yes）** を表示。確定時（および通常時）は専用タスク `orb_sleep`（スタック `6144 B`）へ移譲し、`batteryMonitorTask` 停止 → `PreSleepCallback`（Transfer/Sync 停止）→ 純黒シールド表示を LVGL 本体タスク（40 KB スタック）に 60ms で描画委譲 → **`esp_lv_adapter_pause(2000)`**（失敗時は安全にスリープ中断）→ LVGL 停止完了後に初めて輝度 0＋CO5300 `DISPOFF (0x28)` + `SLPIN (0x10)` → `wifiStaDisconnect()` → `setImuSuspended(true)`（QMI8658 `CTRL7=0x00`）→ `s_i2c_mutex` ドレイン → ボタン離上待ち → `gpio_hold_en(BSP_LCD_RST / BSP_LCD_TOUCH_RST / BSP_LCD_CS / BSP_I2C_SCL / BSP_I2C_SDA / BSP_LCD_TOUCH_INT)`＋`ESP_PD_DOMAIN_RTC_PERIPH` 保持 → `gpio_wakeup_enable(GPIO_NUM_0, LOW)`＋`esp_light_sleep_start()` へ移行。復帰時は `gpio_hold_dis()` → CO5300 `SLPOUT (0x11)` + 120ms + 輝度 0 + `DISPON (0x29)` → **`esp_lv_adapter_resume()`** → `bsp_display_lock(-1)` でシールド解除・タッチ再有効化・`lv_obj_invalidate()` → LVGL 本体タスクの描画完了（100ms）を待ってから輝度復帰 → IMU・`batteryMonitorTask` 再開。**重要教訓**: (1) 補助タスク（4 KB）から直接 `lv_refr_now()` を呼ぶとスタックオーバーフローで強制再起動し、CO5300 起動直後の白画面（約 5 秒）→ ランチャー復帰となるため描画は必ず 40 KB スタックの LVGL 本体タスクへ委譲すること。(2) `esp_lv_adapter_pause()` 完了前に `bsp_display_brightness_set(0)` を呼ぶと LVGL の QSPI DMA と衝突し、また `batteryMonitorTask` のロックなし `lv_async_call()` や未保持 I2C0/Touch INT ピンのスリープ時絶縁は復帰後の画面／タッチフリーズを引き起こすため厳禁。自動スリープおよび `MotionMode::OFF` 時も QMI8658 を自動パワーダウン。
- **2026-12-12 — 懐中時計アプリ (`brookesia_app_watch`)・ランチャー 2×2 化・スリープ時刻ドリフト対策実装**:
  - **ランチャー 2×2（4 アイコン/ページ）化 (`orb_sys`)**: `buildRoundStylesheet()` を `table.size = 312×312`・`icon.main.size = 136×136`・`image = 88×88 / 80×80` へ調整し、`Photo` / `Settings` / `Watch`（＋空き 1 枠）を 1 ページ目に収容。
  - **スリープ時刻ドリフト対策 (`orb_sys/time_sync.cpp`, `sdkconfig.defaults`)**: Waveshare 1.75C は外付け PCF85063 RTC 非搭載のため、(1) `CONFIG_RTC_CLK_SRC_INT_8MD256=y`＋スリープ直前 `rtc_clk_cal(RTC_CAL_8MD256, 512)` によるオフライン精度向上、(2) 起動時および Light Sleep 復帰時のバックグラウンド Wi-Fi STA + SNTP（`ntp.nict.jp`, JST-9、同期後自動切断、SoftAP 稼働中は抑止）自動時刻同期、(3) NVS `sys_cfg/wall_ts`（`>= 1700000000` ガード）の保存・復元を実装。なお ESP-IDF 既定の `CONFIG_LWIP_SNTP_MAX_SERVERS = 1` のため `ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.nict.jp")` を使用する。
  - **アンティーク懐中時計アプリ (`components/brookesia_app_watch/`, `tools/gen_watch_assets.py`)**: Pillow 4× スーパーサンプリングで 466×466 Baseline JPEG（表面 OMEGA Chronotachymètre 5 重タキメーター文字盤 `60 KB`・裏面 Cal.19''' 唐草彫刻真鍮ムーブメント `55 KB`）＋透過 ARGB8888 スプライト 12 種（針 4 本・切りテンプ・ヒゲゼンマイ・テンプ受け・ガンギ車・四番車・中央クロノ車・9 柱コラムホイール・レバー）＋ 112×112 アイコンを生成・同梱（計 `390 KB`）。起動時に PSRAM RGB565（`434 KB × 2`）へデコード、終了時に完全解放。表裏切替は実機検証の結果、中間フリップ演出を廃して即時排他切替（表面で左スワイプ → 裏面、裏面で右スワイプ → 表面）とし、LVGL 9 の円形クリップは `LV_OBJ_FLAG_CLIP_CORNER` ではなく `lv_obj_set_style_clip_corner(obj, true, 0)` を使用する。ESP-IDF v5.5.6 ビルド成功。
- **2026-12-12 — Sony α9III ライブビューアプリ (`brookesia_app_alphaview`) 実装とハードウェア制約知見**:
  - **ハードウェア回路制約（`ESP32-S3-Touch-AMOLED-1.75C-schematic.pdf` 確認結果）**: Type-C (`H1`) は `CC1/CC2` が 5.1kΩ GND 固定（Sink 専用）かつ AXP2101 に VBUS 5V 出力回路がないため、ソフトウェア単独での USB Host 給電不可 → Wi-Fi（PTP-IP）専用設計とした。一方、電源ボタン（`Key2` / `PWR`）は `AXP2101 PWRON` に加え `T1` (BSS138) 経由で `GPIO3` (`SYS_OUT`, 非押下 LOW / 押下 HIGH) へ直結しており、30〜800ms 短押し離し判定により電源オフ長押しと衝突せず低遅延シャッターレリーズが可能。
  - **構成とメモリ設計 (`components/brookesia_app_alphaview/`, `orb_sys::WifiStaInfo::gw_str`)**: Core 0（SSDP 探索＋PTP-IP TCP 15740 Command/Event・Sony PTP 2/3 ハンドシェイク・33ms 間隔 `GetObject 0xFFFFC002`・500ms `0x9209` 差分ポーリング・`0x9207` 半押し/全押しレリーズ・`0xFFFFC001/C003` 撮影直後プレビュー）と Core 1（`esp_new_jpeg` PSRAM デコード＋`S = min(W,H)` 1:1 魚眼センタークロップ 466×466 ダブルバッファ）を最新フレーム上書きメールボックスで疎結合化。AF/顔/トラッキング枠は 16 個の事前確保 LVGL レチクルプールを映像切替と同一 `lv_timer` ティックで同期更新（撮影 HUD 例外として `border_width = 2, radius = 4, bg_opa = TRANSP`）。カメラ用 Wi-Fi 資格情報・IP は専用 NVS 名前空間 `"alphaview"` へ隔離し、`orb_sys` のホーム Wi-Fi 優先リストを汚染しない。
  - **実機 USB 自動フラッシュ維持 & Sony Wi-Fi Direct 互換対策 (`orb_sys.cpp`, `wifi_sta.cpp`, `sdkconfig.defaults`)**: `CONFIG_PM_ENABLE=y` 下の DFS 周波数切替で Windows の USB-Serial-JTAG (`COM3`) が不安定化する問題に対し、`vbus_in == true` の間 `ESP_PM_CPU_FREQ_MAX` ロックを保持してランチャー画面からの自動フラッシュを維持（バッテリー駆動時は解放）。また Sony α9III `DIRECT-xxxx` 接続時の `WIFI_REASON_AUTH_EXPIRE (r=2)` / `Auth failed` 対策として、`CONFIG_ESP_WIFI_ENABLE_WPA3_SAE=y` + `CONFIG_ESP_WIFI_ENABLE_SAE_H2E=y` を有効化し、`wifiStaConnect()` で `WIFI_BW_HT20`・`WIFI_PS_NONE`＋2 段階接続（Pass 0: PMF 無効の純粋 WPA2-PSK → Pass 1: WPA3-SAE H2E + PMF）と切断理由コード表示を実装。
  - **α9III 実機検証で確定した PTP 3 / スタック知見 (`sony_prop_parser.cpp`, `liveview_decoder.hpp`, `alphaview_controller.cpp`)**: (1) Sony PTP 3 の `0x9209` 列挙型（`FormFlag = 0x02`）は「対応値リスト」「現在選択可能値リスト」の 2 連 `u16 count + values` 構造であり、2 リストともスキップすることで全 481 プロパティ（13,269 B）を完全パース可能。(2) `0xD023`（実効 ISO）が 0 のときは `0xD21E`（ISO AUTO 等）を上書きしない。(3) Core 1 の `av_dec_task` は Flash/NVS 非使用のため `xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)` で `16 KB` スタックを PSRAM 側へ配置（`x_lut[466]` もメンバ退避）、`av_ptp_task` は `6 KB` 内部 SRAM とすることで `esp_wifi_init()` の内部 SRAM 不足（`Wi-Fi out of RAM`）と JPEG デコード時のスタック枯渇を同時回避。(4) `lv_textarea` に `styleFlatContainer()`（`LV_OBJ_FLAG_SCROLLABLE` 解除）を適用すると 1 文字目が不可視になるため、`Settings` と同様に個別スタイルを設定する。ESP-IDF v5.5.6 ビルド成功（`esp-brookesia.bin`: `0x3fc560`、6MB `factory` に対し 34% 空き）。
  - **重要再発防止策（ハードウェア Light Sleep 時の Wi-Fi 競合クラッシュ対策）**: `orb_sys::lightSleepWorkerTask()` は `wifiStaDisconnect()` で `esp_wifi_deinit()` + `esp_netif_destroy_default_wifi()` を実行するため、アクティブな TCP ソケットや再接続タスクを持つアプリ（`AlphaView` 等）は必ず `orb_sys::registerPreSleepCallback()` を登録し、コールバック内で `lv_image_set_src(..., nullptr)` とタスク・ソケット完全停止（`_ctrl.stop(false)`）を完了させること（未登録だと LWIP/Wi-Fi 競合でパニック再起動し白画面→ランチャー復帰となる）。復帰後は `reconnect()` から `start()` へ自動再起動させる。
- **2026-12-15 — AlphaView ライブビュー HUD 刷新（α9 III 準拠・黒縁アウトライン・最小 16px）**:
  - 実機撮影（`temp/fisheye.jpg`）に基づき、1.75 インチ真円 AMOLED 上での判読下限を **`16px` 以上**（上部状態 `16px`・下部 AF/ISO `18px`・主露出 SS/F/EV `20px`）へ引き上げ、Sony α9 III 同様に **上部＝モードバッジ＋バッテリー＋残り枚数＋ドライブ/WB/AFエリア**、**下部＝露出トライアングル＋AFインジケータ＋ISO** へ再配置した。
  - 動的背景（白飛び〜暗所）でのコントラスト確保のため、半透明ピルを廃止し **単一 `lv_label`（`pad_all = 1`）+ `LV_EVENT_DRAW_MAIN_BEGIN` 4 方向斜めオフセット（`±1px`, `#000000`）描画の `OutlinedLabel`（ダーティキャッシュ付き）＋ `static lv_grad_dsc_t` 上下薄グラデーション（`LV_OPA_50`/`LV_OPA_60`、LVGL 9 に `LV_OPA_55` は非存在）** を導入。**重要教訓**: 当初 1 項目あたり背面 4 ラベル＋`wrap` の計 6 `lv_obj_t`（計 +66 オブジェクト）を生成したところ、`LV_USE_CLIB_MALLOC=y` + `SPIRAM_MALLOC_ALWAYSINTERNAL=512` により Wi-Fi 接続前の内部 SRAM が約 15KB 余計に圧迫され `r=2`/`r=4` 接続エラーが発生した。`LV_EVENT_DRAW_MAIN_BEGIN` 単一ラベル描画へ置換して 55 オブジェクト削減することで内部 SRAM 消費を元水準へ戻した。`tools/gen_orb_fonts.py` へ α 風ドライブモード専用アイコン 4 種（`ORB_ICON_DRV_{SINGLE,CONT,TIMER,BRK}`、ブラケットは 16px 視認性重視の `[□]` 形状）を追加し、α9 III 実測 `0x5013` 値（`0x1`=単写, `0x18010`=Hi+, `0x10002`=Hi, `0x18015`=Mid, `0x18012`=Lo, `0x38003..5`=タイマー, `0x4xxxx`〜`0x7xxxx`=各種ブラケット）へ完全対応。
- **2026-12-15 — AlphaView 画角合わせオーバーレイ（Ghost / Sobel Edge）& 専用ギャラリー（`/littlefs/alphaview/`）実装**:
  - **独立ストレージ (`storage/alphaview_gallery.cpp`)**: PWR 短押し撮影時に取得した PostView JPEG（未取得時は直前 LiveView JPEG）を `/littlefs/alphaview/av_XXXXXXXX.jpg` へ原子的保存（最大 200 枚、空き 512 KB 未満で最古削除）。`Photo` アプリの正方形専用領域（`/littlefs/photos/`）とは完全分離し、ランチャー追加なしの内部画面 `VIEW_GALLERY` で閲覧・中央タップ参照設定・確認モーダル付き削除を完結させた。
  - **Core 1 直接合成 (`LiveViewDecoder`)**: 参照設定時に 1 回だけ PSRAM へ `466×466 RGB565`（424 KB）と `8-bit Sobel エッジ強度マップ`（217 KB）を事前生成し、Core 1 のリサイズループ内で **Ghost（25/50/75% 乗算なしビット演算ブレンド）** または **Edge（Low/Mid/High 閾値・Yellow/Red/Cyan/White 色上書き）** を直接合成。8-bit マップ保持により Settings からの閾値・色変更時に再デコード不要で即反映。PostView レビュー表示時はオーバーレイを自動除外。
  - **UI 整理 (`AlphaViewUi`)**: `Frames`（AF/顔/トラッキング枠）を `OSD` に包含（`osd_on && frames_on`）することで下部ドックを 1 列 5 ボタン（`[OSD] [OVL] [Gallery] [Settings] [Home]`、`y=386`, `gap=12`, 幅 `278 px`）へ収約。`Gallery` の PSRAM プレビューバッファは画面離脱時に即解放。設定値（`ovl_mode`, `ovl_opa`, `ovl_eth`, `ovl_ecol`）は NVS `"alphaview"` 永続化。ESP-IDF v5.5.6 ビルド成功（`esp-brookesia.bin`: `0x402f10` / 4,206,352 B、空き 33%）。なお `sdkconfig.defaults` では `LV_FONT_MONTSERRAT_14` が無効のため、UI ラベルには `10/12/16/18/20` を使用すること。
- **2026-12-16 — `wifi out of ram` 恒久対策（AlphaView サブビュー遅延生成 & 離脱時破棄）**:
  - **根本原因**: `AlphaViewUi::begin()` が Wi-Fi 初期化前に全 7 ビュー（`GALLERY`・`SETTINGS`・`WIFI_LIST`・`WIFI_PASS` の `lv_keyboard`・`IP_INPUT` を含む 150+ 個の `lv_obj_t`）を一括事前生成していたため、Settings/Gallery へのボタン追加で `LV_USE_CLIB_MALLOC=y` + `SPIRAM_MALLOC_ALWAYSINTERNAL=512` 下の内部 SRAM が枯渇し `wifi out of ram` が再発した。
  - **恒久対策**: `begin()` の事前生成を常駐ビュー（`CONNECT`, `LIVE`）のみに限定し、他 5 サブビューは `showView()` 遷移時に遅延生成・離脱時に `lv_obj_delete_async()` で即破棄する構造へ変更（`openWifiPassFor` / `openIpInput` は `showView()` 後にウィジェット値を設定）。あわせて `AGENTS.md`・`ARCHITECTURE.md`・`alphaview/DESIGN.md`・`orb-ui-design/SKILL.md` へ再発防止ルールを明文化した。
- **2026-12-16 — 通常起動時 USB-Serial/JTAG (`COM3`) 未認識（BOOT モード強制）の恒久対策**:
  - **根本原因**: `CONFIG_PM_ENABLE=y` + `CONFIG_FREERTOS_USE_TICKLESS_IDLE=y` 下でバッテリー駆動中（`vbus_in == false`）に CPU が 80 MHz / Tickless Idle 状態となり、USB ケーブル後挿し時に `batteryMonitorTask` の 5 秒ポーリングより先に Windows の USB Enumeration が走って失敗していた。
  - **恒久対策**: `sdkconfig.defaults` で `CONFIG_PM_ENABLE=n` / `CONFIG_FREERTOS_USE_TICKLESS_IDLE=n` に固定し、通常起動・後挿し時の USB-Serial/JTAG 自動認識を常時安定化（BOOT ボタンによる `esp_light_sleep_start()` は `CONFIG_PM_ENABLE` 非依存のためそのまま維持）。`AGENTS.md` / `ARCHITECTURE.md` に禁止ルールを明記した。
- **2026-12-16 — AlphaView ギャラリー黒画面修正 & カメラ側シャッター自動取り込み対応**:
  - **黒画面の根本原因**: `SonyPtpClient::fetchPostViewImage()` がフル解像度本画像ハンドル `0xFFFFC001`（数 MB〜RAW）を先に要求し、256 KB の `_rx_buf` で途中切り捨てられた破損／2048px 超 JPEG をそのまま LittleFS へ保存していたため、ギャラリー再生時に `decodeJpegToSquare466()` が失敗して真っ暗表示となっていた。
  - **修正**: `fetchPostViewImage()` をリサイズ済み PostView `0xFFFFC003` 専用（`len < rx_cap` 必須）に限定し、保存前に `LiveViewDecoder::isDecodableJpeg()` でヘッダ・解像度（`<= 2048px`）を検証、不可時は確実にデコード可能な直前 LiveView JPEG（`1024×680`）をフォールバック保存する設計へ変更。さらに 500ms `pollDeviceProps` で `obj_in_mem` (`0xD215`) 変化または `remain_shots` (`0xD249`) 減少を検知し、カメラ本体側シャッター操作でも自動取り込み＋フラッシュ通知を行うようにした。
- **2026-12-17 — AlphaView OVL 参照時 PSRAM 共用化・再生/OVL 完全分離・大型 2 段ドック・全画面最小 20px フォント化**:
  - **OVL アクティブ時ギャラリー `Corrupt Image` の根本原因と修正**: OVL 参照画像（`_ref_rgb565` 424KB + `_ref_edge` 217KB）保持中にギャラリーが独立 1.39 MB 中間デコードバッファを新規確保しようとして 8 MB PSRAM 連続ブロックが枯渇していた。`LiveViewDecoder::decodeJpegToSquare466ReuseBuf()` で既存の `_dec_buf` を `_dec_mux` 排他で共用することでギャラリー表示時の追加デコードバッファをゼロ化し、さらに参照設定時も表示済み RGB565 から直接 `setReferenceRgb565()` で二重デコードを排除。
  - **UI 改善**: 再生画面（`BROWSE`: `[Back]/[Delete]` のみ）と OVL 参照選択画面（`PICK_REF`: `[Back]/[Use]` のみ・ゴミ箱なし）を完全独立させ、両画面に左右スワイプを追加。ライブビュードックを大型 2 段配置（`54×54 px`、上段 `OSD/OVL/Gallery`、下段 `Settings/Home` 間隔 `64px`＋`Home` ローズ色）へ改め誤タップを防止。AlphaView 全 7 画面の最小フォントサイズを `20px`（`montserrat_20/22`・`orb_font_icons_22`、Edge Color は 2×2 グリッド `"Yellow"/"Red"/"Cyan"/"White"`）へ引き上げ。
  - **Sony `0xD26A` (`LiveViewImageQuality`) 修正**: 実機仕様は **`0x01=Low` / `0x02=High` の 2 値のみ** であり、従来の 3 段階（`High=0x03`）送信でカメラ側ストリームが停止していた。UI・マッピングとも 2 段階（`Low` / `High`）へ修正し、`showView(LIVE)` 復帰時に `_last_frame_seq = 0` リセットを追加。
- **2026-12-17 — 接続直後の白画面パニック再起動（`orb_sntp` × フォアグラウンド Wi-Fi 競合）の恒久対策**:
  - **根本原因**: 起動/スリープ復帰直後に裏で走る `orb_sntp`（`components/orb_sys/time_sync.cpp`）が最大 12 秒の SNTP 同期待機後に無条件で `wifiStaDisconnect()`（`esp_wifi_deinit()` + `esp_netif_destroy_default_wifi()`）を実行していたため、起動直後に `AlphaView` を開いてカメラと TCP 通信を開始すると、裏から netif を破壊され LWIP パニック→白画面リセット（ランチャー復帰）が発生していた。
  - **恒久対策 & 再発防止ルール**: `orb_sys::setForegroundWifiBusy(bool)` / `isForegroundWifiBusy()` を新設し、フォアグラウンドで独自に Wi-Fi/TCP を張るアプリ（`AlphaView` 等）は `begin()` で `true`・`destroy()` で `false` を必ず設定する。バックグラウンドサービス（`orb_sntp` 等）は `isForegroundWifiBusy()` が `true` または接続中 SSID が自分が接続した SSID と異なる場合は **絶対に `wifiStaDisconnect()` を呼ばない** こと。あわせて `av_ptp_task` スタックを `8192 B` へ拡大し、`ssdp_discovery.cpp` の `rx[768]` を PSRAM へ退避した。
- **2026-12-17 — `LV QUALITY = HIGH` 時の画面フリーズ対策（`esp_new_jpeg` 自動ダウンスケール & 256 KB RX/MB 拡張）**:
  - **根本原因**: Sony α9III の `0xD26A = 0x02 (HIGH)` は高解像度/大容量 JPEG（最大 `1616×1080` → 非圧縮 RGB565 `3.49 MB` > `MAX_DEC_BUF_BYTES 2 MB`、または JPEG サイズ > 従来の `128 KB` メールボックス / `160 KB` RX バッファ）を送出するため、全フレームがサイレントドロップされライブビューが直前フレームで停止していた。
  - **恒久対策**: `LiveViewDecoder::decodeJpegIntoDecBufLocked()` にて、`out_len > 900 KB` かつ短辺 `> 480 px` の JPEG は `esp_new_jpeg` の `cfg.scale`（短辺 `472 px`・長辺 8 の倍数丸め、例: `1616×1080` → `704×472` = `649 KB`）で自動ダウンスケールデコードするようにし、`_dec_buf` の PSRAM 消費を約 `728 KB` 削減。浮いた PSRAM 予算で `PSRAM_RX_CAP` / `PSRAM_MB_CAP` を `256 KB` へ拡張（総 PSRAM 消費は従来比 `-248 KB` 純減）しつつ、各境界にレート制限付き診断ログを追加した。
