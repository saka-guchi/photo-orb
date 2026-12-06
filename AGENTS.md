# PhotoOrb Workspace Rules (`AGENTS.md`)

このリポジトリは Waveshare `ESP32-S3-Touch-AMOLED-1.75C` 公式リポジトリのフォーク（作業ブランチ: `feat/photo-orb`）であり、円形 466×466 AMOLED 写真ビューアアプリ **PhotoOrb** を開発するためのワークスペースです。

## 1. 参照ドキュメント

実装・設計変更時は必ず以下のドキュメントを正本として参照してください。

- 機能仕様書: [docs/photo-orb/SPEC.md](docs/photo-orb/SPEC.md)
- アーキテクチャ設計書: [docs/photo-orb/ARCHITECTURE.md](docs/photo-orb/ARCHITECTURE.md)
- 実機レス検証ハーネス: [tools/uploader-mock/README.md](tools/uploader-mock/README.md)

## 2. 編集許可範囲と Upstream マージ方針

将来の Waveshare 公式リポジトリ（`origin/main`）からの upstream マージ時のコンフリクトを最小化するため、編集範囲を厳格に制限します。

- **編集許可ディレクトリ / ファイル**:
  - `AGENTS.md`（本ファイル）
  - `docs/photo-orb/`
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
    - `components/brookesia_app_photo_orb/`: PhotoOrb 本体（閲覧・転送・LittleFS・JPEG デコード）
    - `components/brookesia_app_settings/`: 466×466 円形最適化 Setting アプリ（v1 軽量実用セット）
    - `components/photo_orb_sys/`: 466×466 円形専用 Stylesheet・AXP2101 バッテリー監視・Wi-Fi/時計ステータスバー更新の共通サービス
  - 依存コンポーネント追加（例: `joltwallet/littlefs`）も `components/brookesia_app_photo_orb/idf_component.yml` 内に閉じる。
  - 既存ファイルの変更は原則として `partitions.csv`・`sdkconfig.defaults`・`main/main.cpp`（円形 Stylesheet 適用とシステムステータス更新開始の最小フックのみ）に留める。

## 3. ビルド検証とフラッシュ制約

- **対象ターゲット / ツールチェーン**: `esp32s3` / **ESP-IDF v5.5.6**（VS Code ESP-IDF 拡張機能 + EIM 環境）。
- **必須ビルド確認**:
  - ファームウェアのソースコード・CMake・パーティション・sdkconfig を変更した後は、必ず `examples/esp-idf/03_esp-brookesia` で `idf.py build`（または VS Code ESP-IDF ビルド）を実行し、**コンパイルエラー 0 件** であることを確認する。
  - ビルド後の `build/esp-brookesia.bin` が `partitions.csv` の `factory` パーティションサイズ（6 MB）に十分収まっていることを確認する。
- **実機フラッシュ禁止（事前確認必須）**:
  - `idf.py flash` / `idf.py monitor` 等の実機書き込みコマンドを **ユーザー確認なしに自動実行しない**。ビルド成功後に結果を報告し、書き込み可否をユーザーへ確認する。
- **BSP / LVGL 安全設定の維持**:
  - `examples/esp-idf/03_esp-brookesia/main/main.cpp` の `LVGL_TASK_STACK_SIZE`（40 KB PSRAM スタック）および `sdkconfig.defaults` の PSRAM 設定は削減しない。

## 4. 設計方針とアーキテクチャ原則

1. **32MB Flash パーティション構成**:
   - `nvs` (24 KB) + `phy_init` (4 KB) + `factory` (**6 MB**) + LittleFS `storage` (**24 MB**, マウントポイント `/littlefs`) を基本構成とする。
2. **PC ブラウザ前処理 + ESP32 軽量受信・保存**:
   - 画像クロップ（中央最大正方形フィット）、パン・ズーム（黒余白補完）、外周黒フェード（0%〜100%）、Exif 抽出、466×466 Baseline JPEG エンコードはすべて **PC ブラウザ側 Canvas** で実行する。
   - ESP32 側は SoftAP + `esp_http_server` で `PORB` 単一バイナリフレームを受信・検証し、LittleFS へ原子的書き込み（`.tmp` → `rename()`）を行う。
3. **PSRAM 優先利用とデコード設計**:
   - 大容量バッファ（デコード済み 466×466 RGB565 フレーム `434,312 B ≈ 424 KB` × 2 スロット、JPEG 読み込み一時バッファ、Wi-Fi/LWIP 動的バッファ等）は **8 MB Octal PSRAM (`MALLOC_CAP_SPIRAM`)** を優先使用する。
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
  `photo_orb_sys` / `brookesia_app_photo_orb` / `brookesia_app_settings`（依存 `joltwallet/littlefs 1.20.4`）を組み込み、`esp-brookesia.bin` は `3,310,656 B`（`0x328440`、`factory` 6 MB の 47% 空き）でビルド成功。なお `build/esp-idf/brookesia_app_squareline_demo/` に以前のビルド残骸ディレクトリが残る場合でも、`build/project_description.json`・`build/build.ninja`・`esp-brookesia.elf` 上から `PhoneAppSquareline` が除外されていること、および `xtensa-esp32s3-elf-nm` で `_GLOBAL__sub_I_*PhotoOrbApp*` / `_GLOBAL__sub_I_*SettingsApp*` と `_binary_uploader_html_gz_{start,end}` が ELF にリンクされていることを確認すること。また `examples/esp-idf/03_esp-brookesia/sdkconfig` は `.gitignore` / untracked 管理および `sdkconfig.defaults` からの再生成を前提とする。
- **2026-12-05 — スマホ向けアップローダー UI 簡素化と Transfer 画面の全画面不透明背景化**:
  実機ブラウザ配信用 `tools/uploader-mock/index.html`（`uploader.html.gz`: `14,772 B`）から単体モック・テストパターン・PORB インスペクタ・`X-Auth-Token` 表示を削除し、認証カード先頭配置と 2 本指ピンチズーム／パン（`PointerEvent` + `touchstart`/`touchmove` の `preventDefault()` + `touch-action: none`）を実装した。なお、`tools/uploader-mock/index.html` の開発時は `tools/uploader-mock/mock_server.py` 経由または実機 HTTP サーバー経由で配信する運用に統一した。また LVGL 9 + CO5300 環境で表示中写真の上に `_transfer_box` / `_empty_box` を透過コンテナのまま重ねると下層画像や描画領域が混在・視認性低下するため、`_transfer_box` と `_empty_box` 自体を `466×466` の不透明背景（`LV_OPA_COVER`、`0x000000`）＋中央のソリッドカード（`#0F1522`）構成とし、モード切替時に `lv_image_set_src(_img_obj, nullptr)`、`lv_obj_move_foreground(...)`、`lv_obj_invalidate(_screen)` を確実に呼ぶ設計へ統一した。
- **2026-12-06 — 初見 UX 改善と AMOLED 省電力機能の組み込み**:
  - **Captive Portal & Wi-Fi QR & 時計自動同期**: `TransferServer` に軽量 UDP Port 53 DNS サーバー（`dnsServerTask`）と HTTP 404 → `302 http://192.168.4.1/` リダイレクトを追加し、`CONFIG_LV_USE_QRCODE=y`（`lwip` 依存追加）で Transfer 画面に `WIFI:T:nopass;S:PhotoOrb-XXXX;;` の QR 表示切替＋STA 接続検知時の自動コード復帰を実装した。また `POST /api/auth` の任意 `client_epoch` / `tz_offset_min` で実機 `settimeofday()` をローカル壁時計へ自動同期する（`main.cpp` の `localtime_r` はデフォルト UTC0 運用のためオフセット加算が直結する）。
  - **ブラウザ側操作性**: 2 桁入力完了時の自動認証、`sessionStorage` によるセッション保持、未認証／画像未選択時のアップロードボタン誘導文言、アップロード後の緑バナー＋次画像導線＋メモ自動クリア、ダブルタップでの位置・ズームリセット、削除確認ダイアログを追加した（`uploader.html.gz`: `15,812 B`）。
  - **AMOLED スリープ・ウェイクシールド & 低バッテリー減光・UI 整理**: `photo_orb_sys` に NVS 永続化 `sleep_s`（デフォルト `180` 秒・`0/60/180/600`）と `lv_layer_top()` 上の透明ウェイクシールド（`LV_EVENT_PRESSED` で即時輝度復帰、`RELEASED` で非表示化して下層への誤タップを吸収、Transfer モード中はスリープ抑止）、および非充電・残量 15% 以下時の自動 25% 上限減光を追加。`SettingsApp` は `Back` ヘッダーを上部に固定化し、`PhotoOrbUi` は初回のみ 3.5 秒自動消去ヒントピルおよび明確な `Slide: ON` / `Slide: OFF` 表記へ改善した（ビルド `esp-brookesia.bin`: `3,325,504 B` / `0x32be40`）。
- **2026-12-06 — LVGL 縞状残像の根本原因特定（SPI DMA SRAM 化）と円形ミニマル UI 全面刷新**:
  - **縞状残像の原因と恒久対策**: Waveshare BSP (`esp32_s3_touch_amoled_1_75c.c`) が `use_psram = true`, `buffer_height = 50` (`46.6 KB × 2`) で LVGL 描画バッファを PSRAM に確保する一方、`esp_lcd_panel_io_spi` が `SPI_TRANS_DMA_USE_PSRAM` を使わないため、`spi_master` がフラッシュ毎に内部 DMA SRAM から `46.6 KB`（ダブルバッファ時 `93.2 KB`）の一時バウンスバッファを動的確保していた。Wi-Fi SoftAP 起動により内部 SRAM が断片化・不足すると交互の 50px ストリップ送信が `ESP_ERR_NO_MEM` でドロップされ、CO5300 GRAM 上に前画面が 50px 縞状に残存した。`main.cpp` の Phone 開始前に `photo_orb_sys::configureInternalDmaDrawBuffers(disp)` を呼び出し、CO5300 rounder（2px 境界）を満たす `24 行 × 466 px × 2 B = 22,368 B`（64B アライン `22,400 B`）× 2 本を `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL` で起動直後に固定確保して `lv_display_set_buffers` へ差し替えることでバウンス動的確保をゼロ化した。
  - **純黒モノトーン円形 UI 刷新**: ランチャー/ステータスバー・`PhotoOrbUi`・`SettingsApp` をすべて純黒（`#000000` / `#121214` / `#1E1E22` / `#27272A` / `#E4E4E7` / 控えめ赤 `#2A1416`）ベースへ統一し、`_overlay_card` や `_transfer_box` 内カードの青い矩形枠線を廃止。`_del_backdrop` 全画面化、`setTransferQrMode()` での URL/状態/容量ラベル排他表示＋`lv_obj_invalidate(_screen)` により QR 切替時の重なりを解消した（ビルド `esp-brookesia.bin`: `0x32c280` / 3,326,592 B、空き 47%）。
- **2026-12-06 — `brookesia_app_squareline_demo` の削除と `CMakeLists.txt` 原状回復**:
  - ユーザー要望に基づき `examples/esp-idf/03_esp-brookesia/components/brookesia_app_squareline_demo/` を削除し、`examples/esp-idf/03_esp-brookesia/CMakeLists.txt` の `set(EXCLUDE_COMPONENTS brookesia_app_squareline_demo)` も削除して upstream ボイラープレートへ戻した。将来の Waveshare upstream マージ時に `brookesia_app_squareline_demo/` 配下で delete/modify コンフリクトが出た場合は「削除維持（`git rm`）」で解決する。
