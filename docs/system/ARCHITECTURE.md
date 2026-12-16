# PhotoOrb アーキテクチャ設計書 (`ARCHITECTURE.md`)

本設計書は、既存の [examples/esp-idf/03_esp-brookesia](../../examples/esp-idf/03_esp-brookesia/) の構成調査に基づき、PhotoOrb の Flash パーティション設計、PSRAM/SRAM メモリ予算、画像デコードパイプライン、Wi-Fi SoftAP + HTTP サーバー設計、および ESP-Brookesia 統合設計を定義します。

---

## 1. 既存プロジェクト (`03_esp-brookesia`) 調査結果

### 1.1 プロジェクト構成とビルド設定

| ファイル / 項目 | 現状の確認結果 | PhotoOrb への影響 |
| --- | --- | --- |
| [CMakeLists.txt](../../examples/esp-idf/03_esp-brookesia/CMakeLists.txt) | `project(esp-brookesia)` 標準ボイラープレートのみ | **無改変維持**: `brookesia_app_squareline_demo` 削除に伴い `EXCLUDE_COMPONENTS` 指定不要 |
| `components/brookesia_app_squareline_demo` | ソース・画像アセット計約 **1.66 MB (1,656,472 B)**、`WHOLE_ARCHIVE` 自動登録 | **削除済み**: 不要なサンプルアプリのためディレクトリごと削除し、ランチャーから除外 |
| [partitions.csv](../../examples/esp-idf/03_esp-brookesia/partitions.csv) | `nvs` (`0x6000`), `phy_init` (`0x1000`), `factory` (`4M`) | **要変更**: `factory` を `6M` へ拡張し、`storage` (`24M`, `littlefs`) を追加 |
| 既存バイナリサイズ | `build/esp-brookesia.bin` = **2,670,608 bytes (約 2.55 MB)** | `Squareline` 除外で大幅削減される一方、Wi-Fi/HTTP/LittleFS 追加のため `factory = 6M` へ拡張 |
| [sdkconfig.defaults](../../examples/esp-idf/03_esp-brookesia/sdkconfig.defaults) | 32MB QIO Flash, 8MB Octal PSRAM (80MHz), `SPIRAM_XIP_FROM_PSRAM=y`, `SPIRAM_MALLOC_ALWAYSINTERNAL=4096`, `LV_COLOR_DEPTH=16` (RGB565), `LV_FONT_MONTSERRAT_*` (8..44) | 最小限の追記（`SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` 等）を計画 |
| [main/main.cpp](../../examples/esp-idf/03_esp-brookesia/main/main.cpp) | LVGL タスクは 40KB PSRAM スタック。`phone->initAppFromRegistry()` で自動検出。時計のみ 1s 更新（Wi-Fi/バッテリー未接続）。`nvs_flash_init()` 等は未呼び出し | **最小フック追加**: 466×466 円形カスタム Stylesheet 適用＋`photo_orb_sys`（AXP2101 バッテリー/Wi-Fi ステータス更新・起動時設定復元）開始の数行のみ追加 |
| [dependencies.lock](../../examples/esp-idf/03_esp-brookesia/dependencies.lock) | IDF `5.5.6`, `lvgl/lvgl` `9.5.0`, `brookesia_core` `0.6.0-beta2`, `esp_new_jpeg` `1.0.2`, `cjson` `1.7.19~2`, `waveshare/esp32_s3_touch_amoled_1_75c` `3.0.1` | JPEG/cJSON は導入済み。`joltwallet/littlefs` は PhotoOrb 側へ追加。なお Registry の `espressif/brookesia_app_settings` (v0.7+/v0.8+) は `brookesia_core 0.6.0-beta2` と非互換のため自前プラグインとして実装 |

### 1.2 ディスプレイ BSP・タッチ・ジェスチャーの制約

- **CO5300 QSPI AMOLED (`esp32_s3_touch_amoled_1_75c.c`)**:
  - 解像度 `466 × 466`、`LV_COLOR_DEPTH = 16`（RGB565）。
  - `rounder_event_cb` により描画領域が常に **2px 境界（偶数始点・奇数終点）** に丸められる。466 は偶数のため全画面描画（`0..465`）は境界丸めと完全整合する。
  - `esp_lv_adapter` 描画バッファは PSRAM 上のダブルバッファ（`buffer_height = 50`, `466 × 50 × 2 × 2 = 93,200 bytes` ≈ `91.0 KiB`）。
- **入力・ハードウェア能力 (`esp32_s3_touch_amoled_1_75c.h` / `orb_sys`)**:
  - `BSP_CAPS_SDCARD = 0`、`BSP_CAPS_BUTTONS = 0`（タッチ操作は CST9217 I2C タッチ専用）。
  - **BOOT ボタン（GPIO 0、内部プルアップ・Active Low）短押し**: `orb_sys` が全画面共通で 40ms デバウンス監視し、**ESP32-S3 ハードウェア Light Sleep（`esp_light_sleep_start()` + GPIO 0 低レベルウェイク）** へ移行する。スリープ突入前に Wi-Fi 完全停止・QMI8658 IMU パワーダウン（`CTRL7=0x00`）・AMOLED 純黒＋輝度 0・タッチ無効化を行い、再押下時に再起動なしで即復帰する。なお Wi-Fi 通信中（SoftAP 転送・Google フォト同期・Settings Wi-Fi 接続中）に押下された場合は、切断される旨の **Caution モーダル（`×` Cancel / `✓` Yes）** を表示して確認を取る。また通常時はオンデマンド Wi-Fi（同期/設定時のみ接続）・Motion OFF/自動スリープ時の IMU パワーダウンにより省電力化する（**USB-Serial/JTAG 自動フラッシュ維持のため、`CONFIG_PM_ENABLE` / `CONFIG_FREERTOS_USE_TICKLESS_IDLE` は無効固定とする**）。
- **Brookesia ナビゲーションバー / ジェスチャー (`esp_brookesia_phone_manager.cpp`)**:
  - `Manager::processGestureScreenChange()` はアプリの `flags.enable_navigation_gesture == 1` のとき画面下端にインジケータバーを表示する。
  - 完全枠なし 466×466 表示のため、PhotoOrb では `App::Config` で `enable_navigation_gesture = 0`、かつ `status_bar_visual_mode = StatusBar::VisualMode::HIDE`、`navigation_bar_visual_mode = NavigationBar::VisualMode::HIDE` を指定する。

---

## 2. 32MB Flash パーティション設計

### 2.1 新 `partitions.csv` レイアウト

32MB Flash（`0x2000000` = `33,554,432 bytes`）、カスタムパーティションテーブルオフセット `0x8000` における配置は以下の通りです。すべての App/Data パーティションを 64KB（`0x10000`）および 4KB（`0x1000`）境界にアラインします。

```csv
# Name,   Type, SubType,  Offset,   Size,     Flags
nvs,      data, nvs,      0x9000,   0x6000,
phy_init, data, phy,      0xf000,   0x1000,
factory,  app,  factory,  0x10000,  0x600000,
storage,  data, littlefs, 0x610000, 0x1800000,
```

| 領域 | 開始アドレス | 終了アドレス | サイズ | 用途・備考 |
| --- | --- | --- | --- | --- |
| Bootloader + Partition Table | `0x000000` | `0x008FFF` | 36 KB | IDF ブートローダ＋テーブル (`0x8000`) |
| `nvs` | `0x009000` | `0x00EFFF` | 24 KB | Wi-Fi キャリブ・`photo_orb` 設定保存 |
| `phy_init` | `0x00F000` | `0x00FFFF` | 4 KB | PHY 初期データ |
| `factory` | `0x010000` | `0x60FFFF` | **6 MB** (6,291,456 B) | ファームウェア本体（`Squareline` 除外後ベースに Wi-Fi/HTTP/LittleFS/`PhotoOrb`/`Setting` を含めても 3MB 前後見込、約 3MB の余裕） |
| `storage` | `0x610000` | `0x1E0FFFF` | **24 MB** (25,165,824 B) | LittleFS 写真・JSON メタデータ保存領域 |
| 未使用予備領域 | `0x1E10000` | `0x1FFFFFF` | 約 1.94 MB | 将来の coredump / 追加領域用マージン |

> **補足**: `joltwallet/littlefs`（ESP-IDF v5.5 対応版）では `SubType = littlefs`（`0x83`）をそのまま利用可能。もしビルドツール側の都合でエラーが出る場合のみ `spiffs` サブタイプへフォールバックする余地を残すが、IDF v5.5.6 では `littlefs` が標準サポートされている。

### 2.2 ストレージ容量見積り

- 物理パーティションサイズ: `24 MiB = 25,165,824 bytes`
- LittleFS メタデータ / ブロック管理オーバーヘッドおよび安全余裕（`512 KB` 予約）を考慮した実効利用可能容量: **約 22〜23 MB**
- 466×466 Baseline JPEG（`quality = 0.90`）+ サイドカー JSON（~400 B）の 1 枚あたり平均サイズ: **約 60 KB**
- 想定保存可能枚数: **約 350〜380 枚**（ソフト上限 `500 枚`）

---

## 3. 画像フォーマット・デコーダ・メモリ予算

### 3.1 画像フォーマットとデコーダ選定

| 候補 | 1枚 Flash 容量 | デコード速度 / 難易度 | メモリ / 既存依存 | 採用判断 |
| --- | --- | --- | --- | --- |
| **Baseline JPEG + `esp_new_jpeg`** | **40〜90 KB** | 高速（ESP32-S3 SIMD 最適化、直接 RGB565_LE 出力） | 既に `dependencies.lock` に導入済み | **採用** |
| PNG (`libpng`) | 200〜400 KB | 遅い・作業 RAM 大 | 466×466 写真では圧縮効率が悪い | 不採用 |
| 生 RGB565 | 434 KB 固定 | デコード不要 | Flash 消費が約 7 倍（約 50 枚しか入らない） | 不採用 |
| LVGL FS + `esp_lv_decoder` | 40〜90 KB | LVGL キャッシュ設定変更要 | JPEG バッファ寿命をアプリ側で制御しづらい | 不採用 |

#### `esp_new_jpeg` の `520×520` / `466×466` 利用上の制約と設計

[esp_jpeg_dec.h](../../examples/esp-idf/03_esp-brookesia/managed_components/espressif__esp_new_jpeg/include/esp_jpeg_dec.h) の仕様より:
- `520` / `466` ともに **`scale = {0, 0}`、`clipper = {0, 0}`、`rotate = JPEG_ROTATE_0D`、`block_enable = false`** でフルフレームデコードを行う。
- `output_type = JPEG_PIXEL_FORMAT_RGB565_LE` を指定し、LVGL 9 (`LV_COLOR_FORMAT_RGB565`) と色変換なしで一致させる。
- 出力バッファ `outbuf`（最大 `520 × 520 × 2 = 540,800 bytes ≈ 528.1 KiB`、`466×466` 後方互換時は先頭 `434,312 bytes` を使用）は **16 バイトアライン必須** のため、PSRAM 上に `heap_caps_aligned_alloc(16, 540800, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)` で 2 スロット確保する。
- 視差 ON 時（`520×520` 画像）は `lv_image_set_offset_x/y` で `-27..+27 px`（中央基準 `-27 + dx`）をスライド描画し、`466×466` 画像は自動で中央 `(0, 0)` 表示へフォールバックする。水平維持（Portal）時は `lv_image_set_rotation`（アンチエイリアス OFF・`1.5°` デッドバンド＋描画間引き）で重力ロール角 `-θ` を適用する。

### 3.2 PSRAM (8 MB) & 内部 SRAM メモリ予算

#### 8 MB Octal PSRAM (`8,192 KB`) 予算

| 用途 | 確保タイミング | サイズ見積り | 備考 |
| --- | --- | --- | --- |
| XIP (Instruction + Rodata in PSRAM) | ブート時 | ~1,800 KB | `CONFIG_SPIRAM_FETCH_INSTRUCTIONS/RODATA=y` |
| LVGL タスクスタック + BSP ダブルバッファ | ブート時 | ~134 KB | 40 KB スタック + 93.2 KB (50 行×2) |
| Brookesia コア・ランチャー資産 | 常駐 | ~600 KB | ランチャーアイコン・スナップショット等 |
| **PhotoOrb RGB565 フレームバッファ × 2 スロット** | **`run()` 時のみ** | **1,056 KB** | `540,800 B × 2`（`520×520` 視差マージン対応、`466×466` 後方互換）。`close()` で即解放 |
| **JPEG ファイル読み込み一時バッファ** | **デコード時のみ** | **最大 256 KB** | PSRAM 上で都度または単一再利用（`close()` で即解放） |
| `esp_new_jpeg` デコーダワーク領域 | デコード時のみ | ~32 KB | デコード完了直後に `jpeg_dec_close()` で解放 |
| Wi-Fi / LWIP 動的バッファ（転送モード時） | AP 起動時 | ~120〜200 KB | `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` を有効化 |
| **合計（最大同時使用）** | — | **~3.8 MB / 8.0 MB** | **4 MB 以上の十分な余裕あり** |

#### 内部 SRAM 保護ルール（`wifi out of ram` 再発防止）

- `sdkconfig.defaults` は `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL = 512`、`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL = 32768`、`CONFIG_LV_USE_CLIB_MALLOC = y` を設定している。`> 512 B` の確保は PSRAM へ流れるが、**`<= 512 B` の小規模確保（`lv_obj_create()` 1 個あたり数百 B、スタイル・イベント・短いラベルテキスト等）はすべて内部 SRAM を消費する**。
- **Wi-Fi 利用アプリの UI ライフサイクル鉄則**:
  - `begin()` / `run()` で Wi-Fi 初期化前に全画面の LVGL ウィジェットを一括事前生成してはならない（設定画面やキーボード画面を常駐させると機能追加のたびに内部 SRAM が枯渇し `wifi out of ram` が再発する）。
  - 常駐させるのは最小限の主要ビュー（例: `AlphaView` なら `VIEW_CONNECT` と `VIEW_LIVE`）のみとし、サブビュー（`SETTINGS`, `GALLERY`, `WIFI_LIST`, `WIFI_PASS`, `IP_INPUT` 等）は **遷移時に遅延生成（Lazy Build）し、離脱時に `lv_obj_delete_async()` で即破棄＋メンバポインタを `nullptr` クリア** すること（クリックイベントコールバック内での同期 `lv_obj_delete()` は use-after-free となるため必ず `lv_obj_delete_async()` を使用）。
  - 明示的な大容量バッファ確保は必ず `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)` を使用し、Flash/NVS に触れないタスクスタックは `xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)` へ逃がすこと。
- **バックグラウンド SNTP (`orb_sntp`) とフォアグラウンド Wi-Fi アプリの排他制御**:
  - `orb_sys` の起動時/復帰時 SNTP 同期タスク（`time_sync.cpp`）は同期完了後に `wifiStaDisconnect()`（`esp_wifi_deinit()` + `esp_netif_destroy_default_wifi()`）を呼ぶ。フォアグラウンドアプリが Wi-Fi を使用している最中に実行されると、アクティブな TCP ソケット配下の netif が破棄されてパニック再起動（白画面→ランチャー復帰）を引き起こす。
  - Wi-Fi を使用するフォアグラウンドアプリ（`AlphaView` 等）は起動時に `orb_sys::setForegroundWifiBusy(true)`、終了時に `false` を必ず設定し、`orb_sntp` 側は `isForegroundWifiBusy()` または SSID 切替を検知した場合に Wi-Fi 接続/切断をスキップする。
- `orb_sys` コンポーネントに **QMI8658 6 軸 IMU 共通サービス (`qmi8658_imu.cpp`)** を配置し、AXP2101 監視と共有 I2C バス（`bsp_i2c_get_handle()`, QMI8658 アドレス `0x6B`）を共通 Mutex で排他保護しながら 50Hz で加速度・角速度を取得する。相補フィルタ（`α = 0.96`）、姿勢判定（平置き `|az| > 0.85g` vs 垂直/吊り下げ `hypot(ax, ay) > 0.70g`）、伏せ置き即スリープ（`az < -0.85g` 300ms 継続）、ダブルノック検知（120〜400ms）、手首ひねり検知（`|gz| > 180°/s` 往復）を集約し、Photo アプリ等へスレッドセーフに提供する。

---

## 4. LittleFS ストレージ & データ整合性設計

### 4.1 ディレクトリ構造とファイル命名

- マウントポイント: `/littlefs`（パーティションラベル `"storage"`、`format_if_mount_failed = true`）
- 写真ルート: `/littlefs/photos/`
- ID 採番: NVS（`photo_orb.next_id`）で管理する単調増加 `uint32_t` を 8 桁 16 進小文字文字列（`00000001`, `00000002`, ...）としてフォーマット。起動時スキャンで LittleFS 上の最大 ID より小さければ自動補正し重複を防止する。
- ペアファイル:
  - `/littlefs/photos/00000001.jpg`
  - `/littlefs/photos/00000001.json`

### 4.2 原子的書き込み（電源断・途中切断耐性）

```mermaid
sequenceDiagram
    participant Client as PC Browser
    participant HTTPD as esp_http_server
    participant Store as PhotoStore (LittleFS)

    Client->>HTTPD: POST /api/photos ("PORB" + meta_len + JSON + JPEG)
    HTTPD->>HTTPD: 1. X-Auth-Token 検証 & Content-Length 上限確認
    HTTPD->>HTTPD: 2. "PORB" マジック & JSON パース検証
    HTTPD->>Store: 3. /photos/{id}.jpg.tmp へストリーミング書込
    Store->>Store: 4. JPEG SOI/EOI & SOF0 (Baseline 466x466) 検証
    Store->>Store: 5. /photos/{id}.json.tmp へサニタイズ済み JSON 書込
    Store->>Store: 6. rename(.jpg.tmp -> .jpg) & rename(.json.tmp -> .json)
    HTTPD-->>Client: 201 Created (確定メタデータ JSON)
```

- 失敗時・切断時は即座に `.tmp` ファイルを `unlink()` する。
- アプリ起動時の `PhotoStore::scan()` で残存する `*.tmp` をすべて削除する。

---

## 5. Wi-Fi SoftAP + HTTP サーバー + 認証アーキテクチャ

### 5.1 初期化とスレッド間同期モデル

[main/main.cpp](../../examples/esp-idf/03_esp-brookesia/main/main.cpp) は Wi-Fi や NVS を初期化していないため、`TransferServer::start()` 内で以下を冪等に実行する:

1. `nvs_flash_init()`（`ESP_ERR_NVS_NO_FREE_PAGES` / `ESP_ERR_NVS_NEW_VERSION_FOUND` 時は `nvs_flash_erase()` 後リトライ）
2. `esp_netif_init()`（`ESP_ERR_INVALID_STATE` は既初期化として許容）
3. `esp_event_loop_create_default()`（`ESP_ERR_INVALID_STATE` は許容）
4. `esp_netif_create_default_wifi_ap()` + `esp_wifi_init()` + `esp_wifi_set_mode(WIFI_MODE_AP)` + `esp_wifi_start()`

**スレッド安全性の鉄則**:
- `esp_http_server` は専用 FreeRTOS タスクで動作する。
- **HTTP タスク内で LVGL ロック（`LvLockGuard`）を長時間保持しない**。Flash I/O やソケット I/O を LVGL ロック外で完了させた後、`lv_async_call()` で軽量イベント構造体を LVGL スレッドへ渡し、UI ラベル（`Authenticated` / `Receiving...` / `Locked`）を更新する。
- `PhotoStore` のファイル一覧・I/O は専用の `SemaphoreHandle_t`（Mutex）で保護する。

### 5.2 モジュール構成と責務

| モジュール | 主な責務 |
| --- | --- |
| `AuthSession` | `esp_fill_random()` による 2 桁コード生成、128-bit hex トークン管理、単一セッション強制、連続 5 回誤入力での 30 秒ロックアウト＆コード再発行 |
| `TransferServer` | SoftAP 起動/停止、`httpd_start`/`httpd_stop`、全 API ルーティング、`PORB` フレーム逐次パーサ、10 分無通信タイムアウト、gzip 埋め込み HTML 配信 |
| `PhotoStore` | LittleFS マウント・スキャン、原子的保存/削除/メタ更新、NVS 設定永続化、JPEG SOF0 ヘッダ事前検証 |
| `PhotoDecoder` | PSRAM 上の 2 スロット RGB565_LE バッファ管理、`esp_new_jpeg` デコード、破損時エラーハンドリング |
| `PhotoOrbUi` | 閲覧画面・ジェスチャー判定・Exif 重畳カード・確認モーダル・0 枚画面・転送モード画面の LVGL 構築と破棄 |
| `PhotoOrbApp` | `systems::phone::App` 継承、ライフサイクル（`init/run/pause/resume/back/close/cleanResource`）統括 |

### 5.3 Web アセットの埋め込みパイプライン

- 正本は [tools/uploader-mock/index.html](../../tools/uploader-mock/index.html)。
- 実装フェーズで `tools/uploader-mock/index.html` を gzip 圧縮した `components/brookesia_app_photo_orb/assets/uploader.html.gz` を生成し、`CMakeLists.txt` の `EMBED_FILES` でバイナリ埋め込みする（`GET /` で `Content-Encoding: gzip` を付けて 1 発返却）。

---

## 6. ESP-Brookesia 統合とファイル配置計画

### 6.1 計画ディレクトリ構成（実装フェーズ用）

```text
examples/esp-idf/03_esp-brookesia/
├── CMakeLists.txt                          # [無改変] 標準 ESP-IDF プロジェクト定義
├── partitions.csv                          # [最小変更] factory=6M, storage=24M (littlefs)
├── sdkconfig.defaults                      # [最小変更] SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y 等
├── main/
│   └── main.cpp                            # [最小変更] 円形 Stylesheet 適用＋ステータス更新開始フックのみ
└── components/
    ├── photo_orb_sys/                      # [新規追加] 円形 Stylesheet・AXP2101 監視・Wi-Fi/設定同期
    ├── brookesia_app_settings/             # [新規追加] Setting アプリ (v1 軽量実用セット)
    └── brookesia_app_photo_orb/            # [新規追加] PhotoOrb 独立コンポーネント
        ├── CMakeLists.txt                  # SRCS + WHOLE_ARCHIVE + EMBED_FILES
        ├── idf_component.yml               # brookesia_core, esp_new_jpeg, cjson, joltwallet/littlefs
        ├── esp_brookesia_app_photo_orb.hpp
        ├── esp_brookesia_app_photo_orb.cpp # ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR
        ├── assets/
        │   ├── icon_photo_orb_112_112.c    # ランチャーアイコン
        │   └── uploader.html.gz            # tools/uploader-mock/index.html の gzip 版
        ├── storage/
        │   ├── photo_store.hpp/.cpp
        │   └── jpeg_header_check.hpp/.cpp
        ├── decoder/
        │   └── photo_decoder.hpp/.cpp
        ├── transfer/
        │   ├── auth_session.hpp/.cpp
        │   └── transfer_server.hpp/.cpp
        └── ui/
            └── photo_orb_ui.hpp/.cpp
```

### 6.2 `App::Config` と状態遷移

```mermaid
stateDiagram-v2
    [*] --> Launcher: Brookesia Boot
    Launcher --> Viewer: App Icon Tap -> run()
    Viewer --> EmptyView: photo_count == 0
    Viewer --> OverlayMenu: Short Tap (<15px)
    OverlayMenu --> Viewer: Background Tap / 8s Timeout
    OverlayMenu --> DeleteConfirm: Delete Tap
    DeleteConfirm --> OverlayMenu: Cancel
    DeleteConfirm --> Viewer: Confirm (count > 0)
    DeleteConfirm --> EmptyView: Confirm (count == 0)
    OverlayMenu --> TransferMode: Transfer Tap
    EmptyView --> TransferMode: Start Transfer Tap
    TransferMode --> Viewer: STOP / /api/transfer/stop / 10min Timeout (count > 0)
    TransferMode --> EmptyView: STOP / Timeout (count == 0)
    OverlayMenu --> Launcher: Exit Tap -> notifyCoreClosed()
    EmptyView --> Launcher: Exit Tap -> notifyCoreClosed()
    Viewer --> Launcher: pause() or close() -> Full Resource Free
```

- `App::Config` 設定値:
  - `base::App::Config::SIMPLE_CONSTRUCTOR("PhotoOrb", &icon_photo_orb_112_112, false)`（自前フルスクリーンスクリーン管理、またはデフォルトスクリーン使用）
  - `phone::App::Config`:
    - `status_bar_visual_mode = StatusBar::VisualMode::HIDE`
    - `navigation_bar_visual_mode = NavigationBar::VisualMode::HIDE`
    - `flags.enable_navigation_gesture = 0`（下部インジケータバー完全非表示）

### 6.3 `sdkconfig.defaults` への追加予定項目（実装時）

- `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y`（Wi-Fi/LWIP バッファの PSRAM 優先利用で内部 SRAM を温存）
- `CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024`（現行維持、`X-Auth-Token` 受信に十分）
- `CONFIG_HTTPD_MAX_URI_LEN=512`（現行維持）
- `CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y`（明示確認）

---

## 7. 上部ステータスバー（466×466 円形対策）・Setting アプリ・共存アーキテクチャ

### 7.1 既存サンプルアプリ削除（`brookesia_app_squareline_demo`）

不要な `examples/esp-idf/03_esp-brookesia/components/brookesia_app_squareline_demo/` はディレクトリごと削除する。

- コンポーネント自体が存在しないため `examples/esp-idf/03_esp-brookesia/CMakeLists.txt` へ `EXCLUDE_COMPONENTS` を書く必要はなく、`CMakeLists.txt` は upstream 標準のまま維持できる。
- `WHOLE_ARCHIVE` による `SquarelineDemo` の自動登録も発生せず、ランチャーには `PhotoOrb` と `Setting` のみが表示される。

### 7.2 466×466 円形ステータスバー幾何解析とクリップ対策

#### 物理円形ディスプレイの可視弦長

半径 $R = 233\text{ px}$、中心 $(233, 233)$ の円形ディスプレイにおいて、画面上端からの距離 $y$ における水平可視幅（弦長）は $w(y) = 2\sqrt{R^2 - (R - y)^2}$ で定まる:

| 上端からの距離 $y$ | 可視 $x$ 範囲 | 水平可視幅 $w(y)$ | 備考 |
| --- | --- | --- | --- |
| `10 px` | `166 .. 300` | **135 px** | デフォルト Stylesheet（左右端 `x=10` / `456`）は完全に見切れる |
| `20 px` | `139 .. 327` | **189 px** | `480_480` Stylesheet（`offset=26`）でも端要素がクリップされる |
| `22 px` | `134 .. 332` | **198 px** | **カスタム上部中央クラスタ上端** |
| `32 px` | `115 .. 351` | **236 px** | クラスタ中心ライン（`y = 32`） |
| `44 px` | `97 .. 369` | **272 px** | **カスタム上部中央クラスタ下端** |
| `64 px` | `76 .. 390` | **314 px** | ステータスバー下端境界（ランチャー/Setting の `visual_area.y1`） |

#### カスタム 466×466 円形 Stylesheet 設計（`brookesia_core` 無改変）

`Phone` クラスは `addStylesheet()` / `activateStylesheet()` を公開しているため、`brookesia_core/` を編集せずに専用スタイルシートを注入できる。

1. **`StatusBar::Data` 設計（上部中央 1 クラスタ集約）**:
   - `main.size`: `RECT(466, 64)`、`background_color = COLOR(0x1A1A1A)`（`LV_OPA_COVER`）。
     - **重要**: `Display::getAppVisualArea()` は `opacity == LV_OPA_COVER` のときに `visual_area.y1 = status_bar.main.size.height` を自動確保するため、`Setting` 等のアプリコンテンツがステータスバーと重ならない。背景色をランチャー背景 `#1A1A1A` と同色にすることで物理的な帯の違和感をなくす。
   - `area.num = 1`、`area.data[0]`: `size = RECT_PERCENT(100, 100)`（上端からの垂直位置が `y = 22..44` 付近に収まるよう `StatusBar` コンテナ配置または上下オフセットを調整）、`layout_column_align = StatusBar::AreaAlign::CENTER`、`layout_column_pad = 6`。
   - アイコン・フォントサイズ: `icon_common_size = SQUARE(20)`、`text_font = SIZE(16)`、`enable_wifi_icon = 1`、`enable_battery_icon = 1`、`enable_battery_label = 1`、`enable_clock = 1`。
   - **並び順と幅の検証**: [esp_brookesia_status_bar.cpp](../../examples/esp-idf/03_esp-brookesia/components/brookesia_core/systems/phone/widgets/status_bar/esp_brookesia_status_bar.cpp#L44-L47) より、`StatusBar::begin()` は `beginWifi() → beginBattery() → beginClock()` の順に同一 `area[0]` へ Flex Row 追加する（表示順: `[Wi-Fi] [Batt%] [BattIcon] [12:34]`）。合計幅は約 `145〜170 px` であり、$y \in [22, 44]\text{ px}$ の最小弦長 `198 px` 内に十分な余裕で収まる。
   - **`brookesia_core` クリップ判定への注意**: `StatusBar::updateClockByNewData()` と `updateBatteryByNewData()` は `esp_brookesia_core_utils_check_obj_out_of_parent()` が true になると要素を自動非表示にする仕様であるため、`area[0]` の幅は狭めすぎず `RECT_PERCENT(100, 100)` とし、`AreaAlign::CENTER` によって中央寄せする。
2. **`AppLauncherData` 設計**:
   - `PhotoOrb` と `Setting` の 2 アイコンが円形中央の安全領域にバランスよく並ぶよう、`icon.main.size`（例: `SQUARE(150)`）・`icon.image.default_size`（`SQUARE(98)`）・`table.size` を 466×466 用に調整する。

### 7.3 AXP2101 バッテリー & Wi-Fi ステータス供給設計 (`components/photo_orb_sys/`)

- **AXP2101 I2C 読み出し**:
  - [esp32_s3_touch_amoled_1_75c.c](../../examples/esp-idf/03_esp-brookesia/managed_components/waveshare__esp32_s3_touch_amoled_1_75c/esp32_s3_touch_amoled_1_75c.c#L82-L114) が `bsp_i2c_get_handle()` で `i2c_master_bus_handle_t` を公開しているため、新規 I2C バスは作らず `i2c_master_bus_add_device(bus, addr=0x34)` で AXP2101 デバイスハンドルを 1 回だけ登録する。
  - [01_AXP2101/main/port_axp2101.cpp](../../examples/esp-idf/01_AXP2101/main/port_axp2101.cpp#L144-L257) と同じレジスタ定義（`AXP2101_REG_STATUS1/2`・`AXP2101_REG_BAT_PERCENT_DATA`・`AXP2101_REG_ADC_DATA_RESULT0/1`）を用い、初期化時に ADC（Batt/VBUS）を有効化した上で、バックグラウンドタイマーまたは低優先度タスクから **5〜10 秒周期** で読み出す。
  - 取得した値を `LvLockGuard`（短時間保持のみ）または `lv_async_call()` 経由で `phone->getDisplay().getStatusBar()->setBatteryPercent(is_charging, percent)` へ反映する。PMU 応答エラー時はアイコン更新をスキップしクラッシュさせない。
- **Wi-Fi 状態連動**:
  - `photo_orb_sys` が `StatusBar::setWifiIconState()` へのスレッドセーフな更新窓口を提供し、通常待機時は `DISCONNECTED`、SoftAP 転送モード稼働中・接続中は対応ステートへ反映する。

### 7.4 Setting アプリ統合設計 (`components/brookesia_app_settings/`)

- **自前実装の理由**: [dependencies.lock](../../examples/esp-idf/03_esp-brookesia/dependencies.lock) のローカル `brookesia_core` は `0.6.0-beta2` であり、Espressif Component Registry の `espressif/brookesia_app_settings`（v0.7+/v0.8+ の新サービス基盤向け）とは API が一致しないため、`brookesia_core` を変更せず `0.6.0-beta2` 準拠のプラグインとして新規実装する。
- **UI & 設定永続化**:
  - `App::Config`: `status_bar_visual_mode = StatusBar::VisualMode::SHOW_FIXED`、`navigation_bar_visual_mode = NavigationBar::VisualMode::HIDE`、`flags.enable_navigation_gesture = 0`。
  - コンテンツは `getVisualArea()`（`y1 = 64` 〜 `465`）内の円形安全領域（幅約 `280px`、中央配置のスクロールコンテナ）に LVGL リストで構築し、最上段または最下段に `[Back]`（`notifyCoreClosed()`）ボタンを配置する。
  - 設定項目（Display 輝度・Clock 12h/24h・手動時刻・Battery 詳細・Wi-Fi 状態・LittleFS 容量）のうち、輝度と 12h/24h は NVS namespace `sys_cfg` に保存し、起動時に `photo_orb_sys` が自動復元する。

### 7.5 共存ライフサイクルと `main/main.cpp` 最小フック

```mermaid
flowchart TD
    Boot["main.cpp: Display/Phone 初期化"] --> Style["photo_orb_sys: 466x466 円形 Stylesheet 適用 + NVS復元"]
    Style --> Reg["phone->initAppFromRegistry() -> PhotoOrb & Setting 自動登録"]
    Reg --> Loop["Clock(1s) + AXP2101 Battery(10s) + Wi-Fi Status 更新"]
    Loop --> Launcher["Launcher (Screen::MAIN) — StatusBar: SHOW_FIXED"]
    Launcher -->|Tap Setting| Setting["Setting App — StatusBar: SHOW_FIXED"]
    Setting -->|Back / Exit| Launcher
    Launcher -->|Tap PhotoOrb| PhotoOrb["PhotoOrb App — StatusBar: HIDE / NavGesture: 0 (466x466 全画面)"]
    PhotoOrb -->|Exit / notifyCoreClosed| Launcher
```

- `main/main.cpp` への変更は、`phone->begin()` 直前に `photo_orb_sys::applyRoundStylesheet(phone)` を呼び、`phone->installAppFromRegistry()` 後に `photo_orb_sys::startStatusMonitor(phone)` を開始する **最小数行のフックのみ** に限定する。これにより、将来 Waveshare の `main.cpp` が更新されてもコンフリクト解消が容易になる。

---

## 8. Wi-Fi STA 共存 & Google フォト共有アルバム同期アーキテクチャ

既存のオフライン SoftAP 転送機能（`TransferServer`）を 100% 維持したまま、インターネット接続（Wi-Fi STA）および Google フォト共有アルバムからの一括同期を実現する。

### 8.1 Wi-Fi STA 共通管理と AP モード共存（`orb_sys/wifi_sta.cpp`）

- **責務分離**: Wi-Fi STA のスキャン・接続・切断・NVS 永続化（`sys_cfg/sta_ssid`, `sys_cfg/sta_pass`）および共有アルバム URL 管理（`sys_cfg/gphoto_url`、ビルド時 Kconfig `CONFIG_ORB_DEFAULT_GPHOTO_URL` フォールバック対応）を `orb_sys` に集約し、`SettingsApp` と `PhotoApp` の双方から疎結合に利用する。
- **AP / STA 排他ハンドオフ**: 内部 SRAM の断片化・不足を完全に防ぐため、SoftAP 転送モード（`TransferServer::start()`）の起動直前に `orb_sys::wifiStaDisconnect()` で STA と関連 netif をクリーン解放してから `WIFI_MODE_AP` を開始する。また Google フォト同期完了時は、同期開始前に未接続だった STA を自動切断してバッテリーと SRAM を解放する。
- **省電力制御の分離**: `orb_sys::setPowerSaveInhibit(bool)` を導入し、SoftAP 転送中および Google フォト同期中のみ自動スリープを抑止する。

### 8.2 Google フォト共有アルバム ストリーミング同期（`brookesia_app_photo/transfer/google_photos_sync.cpp`）

- **TLS / PSRAM 予算**: `sdkconfig.defaults` で `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`・`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y`（`DEFAULT_CMN`）・`CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS=y` を有効化し、TLS セッション用バッファを PSRAM 側へ逃がすことで LVGL 描画と共存させる。
- **低メモリ HTML ストリームパース**: `esp_http_client_perform()`（`esp_crt_bundle_attach`, `Accept-Encoding: identity`, リダイレクト自動追従）の `HTTP_EVENT_ON_DATA` でチャンク受信しながら、`384 B` のオーバーラップ付きスライディングウィンドウで `https://lh3.googleusercontent.com/...` URL を逐次抽出（アバター `/a/`, `/a-/` 等を除外、最大 `100` 枚）し、HTML 全体を RAM に保持しない。
- **520×520 クロップ直接取得・Exif 抽出（`=d` Range）・重複排除・自動ローテーション**:
  - 抽出した正規化 URL の末尾に `=w520-h520-c` を付与し、`Accept: image/jpeg` で直接 `520×520` 視差対応 JPEG を LittleFS 一時ファイル（`/littlefs/photos/_gsync.jpg.tmp`）へストリーミング保存。
  - 併せて正規化 URL 末尾 `=d`（Google 公式仕様で GPS 以外のオリジナル Exif が保持される）に対し `Range: bytes=0-65535` で先頭 `64 KB`（PSRAM バッファ）のみを軽量取得し、`storage/exif_parser.cpp` により JPEG APP1 / HEIC コンテナ内の TIFF/IFD0/ExifIFD からカメラ機種・レンズ・焦点距離・F値・シャッター速度・ISO・撮影日時を抽出してサイドカー JSON へ保存（既存同期済みで Exif 未取得の写真も次回同期時に自動バックフィル）。
  - 正規化 URL の 64-bit FNV-1a ハッシュ（サイドカー JSON の `source_hash`）で重複判定し、既存一致時は画像ダウンロードをスキップ。
  - 保存数上限（`500` 枚）または空き容量不足時は `PhotoStore::deleteOldestPhoto()` により最古写真から自動ローテーションした上で `PhotoStore::saveFromTmpJpeg()` で原子的保存を行う。
