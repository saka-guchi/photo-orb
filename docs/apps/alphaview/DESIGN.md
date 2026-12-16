# AlphaView 設計仕様書 (`docs/apps/alphaview/DESIGN.md`)

Sony α9III（ILCE-9M3）のライブビュー映像・撮影情報 OSD・AF/顔/トラッキング枠を、Waveshare `ESP32-S3-Touch-AMOLED-1.75C`（466×466 真円 AMOLED）へ Wi-Fi（PTP-IP）経由で表示するアプリ **AlphaView** の設計書です。

---

## 1. 背景と目的（Intent & Why）

- **用途**: 魚眼レンズを装着した Sony α9III のライブビュー映像を、手元の 1.75 インチ真円 AMOLED で確認する専用サブファインダー／モニター。
- **魚眼 × 真円ディスプレイの適合**: 3:2 ライブビュー映像の中央最大正方形（1:1 センタークロップ）を 466×466 真円画面いっぱいへ表示することで、魚眼レンズの円形画角を真円ベゼルと一体化させる。
- **使い勝手優先**: ケーブルや外部給電を不要にするため **Wi-Fi（PTP-IP）専用** とし、カメラ側は SSH オフ／最小限の認証設定で、アプリ起動後に素早くライブビューへ到達できる体験を重視する。

---

## 2. ゴール・非ゴール・アンチゴール

### ゴール（v1 で必ず実現すること）
1. **ランチャー統合**: 独立コンポーネント `components/brookesia_app_alphaview/` として実装し、ランチャーに **`AlphaView`**（112×112 専用アイコン）を自動登録する。
2. **Wi-Fi（PTP-IP）接続と自動探索**:
   - `orb_sys` の既存 Wi-Fi STA 基盤を活用し、カメラ AP（Wi-Fi Direct）および共通ルーター経由（ST モード）の両方に対応する。
   - UPnP/SSDP（`239.255.255.250:1900`, `urn:schemas-sony-com:service:DigitalImaging:1`）で α9III を自動検出し、見つからない場合は NVS 保存済みの前回 IP または STA ゲートウェイ IP（例: `192.168.122.1`）へフォールバック接続する。
   - 手動 IP 入力・前回 IP 記憶・初回ペアリング（固定 GUID + Friendly Name `"AlphaView"` による `Init Command Request`）に対応する。
3. **Sony Camera Control PTP 2 / PTP 3 ライブビュー取得**:
   - PTP-IP（TCP ポート `15740`、Command / Event 2 ソケット）上で `OpenSession` → `SDIO_Connect(1)` → `SDIO_Connect(2)` → `SDIO_GetExtDeviceInfo(0x012C)`（0 バイト時リトライ）→ `SDIO_Connect(3)` → `SDIO_GetAllExtDevicePropInfo`（`0xD221` 確認）→ 初回 1 回のみ `GetObjectInfo(0xFFFFC002)` → `GetObject(0xFFFFC002)` ループ（33ms 以上間隔、`Access_Denied 0x200F` リトライ）を実行する。
   - 終了時は `CloseSession(0x1003)` を送ってから切断する。
4. **魚眼向け 1:1 センタークロップ表示（466×466 真円フルスクリーン）**:
   - `LiveView Dataset` から JPEG を切り出し、`espressif/esp_new_jpeg` で PSRAM 上へデコード。
   - 元解像度 `W × H`（例: `640×424`, `1024×680`, `1616×1080` 等、任意の解像度に動的対応）について、展開サイズが `900 KB` 超かつ短辺 `> 480 px` の場合は `esp_new_jpeg` の `cfg.scale`（短辺 `472 px`・長辺 8 の倍数丸め）で自動ダウンスケールデコードして PSRAM 消費を `~700 KB` 以下に抑えたうえで、中央正方形 `S = min(W, H)` を切り出し `466×466` RGB565 ダブルバッファへスケーリングする。
5. **AF枠・顔枠・トラッキング枠の LVGL ウィジェットオーバーレイ（案 B 採用）**:
   - `LiveView Dataset` ヘッダの `Offset to Focal Frame Info` / `Focal Frame Info Size` から `FocalFrameInfo`（`FocusFrame` / `FaceFrame` / `TrackingFrame`）を解析する。
   - 各枠の座標を **元の矩形フレーム座標系から 1:1 センタークロップ後の 466×466 座標系へ正確に変換** し、事前確保した固定プールの LVGL ウィジェットでライブビュー上へ重ね描画する（映像フレーム更新と同じ LVGL 描画ティック内で同期更新）。
6. **撮影情報 OSD 表示**:
   - `SDIO_GetAllExtDevicePropInfo (0x9209)` のポーリング（差分フラグ活用）で以下の主要プロパティを取得し、円形セーフエリア（上下弧沿い）へ半透明 OSD として表示する：
     - シャッタースピード (`0xD20D`)、F値 (`0x5007`)、ISO (`0xD21E` / `0xD023`)、露出補正 (`0x5010`、`0.0` 時は `±0.0`)
     - カメラバッテリー残量 (`0xD218` / 段階 `0xD20E`)、残り撮影可能枚数 (`0xD249`)
     - 露出モード (`0x500E`)、フォーカスモード (`0x500A`)、フォーカスエリア (`0xD22C`)、WB (`0x5005`)、DRO (`0xD201`)
7. **PWR 物理ボタン短押しレリーズ & カメラ側シャッター自動取り込み & 撮影直後プレビュー**:
   - 基板上の電源ボタン（`Key2` / `PWR`、回路図上 `T1` BSS138 経由で `GPIO3` `SYS_OUT` に接続：非押下 `LOW` / 押下 `HIGH`）の短押し（`30ms〜800ms` で離した時点）を検出し、`SDIO_ControlDevice (0x9207)` で **半押し AF (`0xD2C1=2`) → 全押し (`0xD2C2=2`) → 解放 (`0xD2C2=1`, `0xD2C1=1`)** を送信して撮影する（AXP2101 電源オフ用の長押しでは発火しない）。
   - レリーズ時は画面に一瞬のシャッターフラッシュ演出を出し、撮影完了後（`ObjectInMemory 0xD215` 検知、タイムアウト 1.5 秒）にリサイズ済み PostView `GetObject (0xFFFFC003)` のみを取得（フル解像度 `0xFFFFC001` は数 MB で途中切り捨ての原因となるため要求しない）し、`isDecodableJpeg()` で検証したうえで 1:1 クロップで 2 秒間レビュー表示する（タップで即ライブビュー復帰）。あわせて取得した JPEG（未取得時は直前 LiveView JPEG をフォールバック）を LittleFS の AlphaView 専用領域 **`/littlefs/alphaview/`** へ自動保存する（`Photo` アプリの `/littlefs/photos/` とは完全独立）。
   - 接続中にカメラ本体側のシャッター操作で撮影された場合も、500ms ポーリングで `0xD215` 変化または `0xD249`（残枚数）減少を検知して同様に自動取り込み・保存する。
8. **画角合わせオーバーレイ（OVL）& 専用ギャラリー（`VIEW_GALLERY`）**:
   - 下部 2 段大型 5 ボタン ドック（上段: `OSD` / `OVL` / `Gallery`、下段: `Settings` / `Home`）から操作する。`OVL` ボタンは純粋な ON/OFF トグル専用で、未設定時は `"Set OVL Image\nin Settings"` トーストを 2.2 秒表示する。
   - `VIEW_GALLERY`（`/littlefs/alphaview/` のみ、ランチャー追加なし、左右スワイプ対応）は **再生モード（`BROWSE`: `[Back]`/`[Delete]` のみ）** と **OVL 参照選択モード（`PICK_REF`: Settings の `OVL IMAGE → Select` から起動、ゴミ箱なし・中央タップまたは `[Use]` で即設定）** を完全分離している。プレビューデコードは `_dec_buf` と `_slots[0]` を共用（`decodeGalleryIntoSlot0()`）し、参照設定も表示済み RGB565 から直接 `setReferenceRgb565()` することで PSRAM 枯渇を防ぐ。
   - 参照画像設定時に 1 回だけ PSRAM へ `466×466 RGB565`（424 KB）と `8-bit Sobel エッジ強度マップ`（217 KB）を生成し、Core 1 のリサイズループ内で直接合成する（**Ghost**: 25%/50%/75% 高速ビット演算ブレンド、**Edge**: Low/Mid/High 感度・Yellow/Red/Cyan/White 色選択）。設定値は NVS `"alphaview"` に永続化。
   - `Frames`（AF/顔/トラッキング枠）は `OSD` に包含（`OSD` ON かつ Settings 内 `Frames` ON 時のみ表示）。

### 非ゴール（v1 スコープ外）
- **USB 接続（PTP over USB）**: 回路図確認により本ボードの Type-C は CC 5.1kΩ 固定・VBUS 5V 出力不可のため、ユーザー判断で対象外とした。
- **SSH ポートフォワーディング（ポート 22 / `aes128-ctr`）**: 認証最小限・使い勝手優先のため非対応。**カメラ側前提条件**: α9III の設定で「ネットワーク → 接続/PCリモート → PCリモート機能：入」かつ「アクセス認証設定（SSH）：切」にして平文 TCP `15740` 接続を許可する運用を前提とする。
- **カメラ露出設定の変更・動画録画・IMU ジェスチャーレリーズ**: `SDIO_SetExtDevicePropValue (0x9205)` による F値/SS/ISO/フォーカスエリア変更や録画開始/停止、IMU レリーズは将来拡張として PTP 制御層の拡張ポイントのみ確保し、v1 UI には含めない。
- **映像の録画**: 静止画の撮影時自動保存（`/littlefs/alphaview/`）のみ対応し、動画録画は対象外。

### アンチゴール（技術的に動いても失敗とみなす状態）
- ライブビュー切断・タイムアウト時にフリーズしてホームへ戻れなくなること（常にタッチで再接続または終了可能であること）。
- 1:1 クロップ時の座標変換ミスで AF/顔枠が被写体から大きくズレること。
- 内部 SRAM 枯渇により CO5300 へ縞状残像が出たり、Wi-Fi や他アプリ（`Photo` の SoftAP 転送等）が壊れること。

---

## 3. 採用したアプローチと検討結果（Approaches）

| 案 | 概要 | トレードオフ | 採否 |
| :--- | :--- | :--- | :--- |
| 案 A | デュアルコア並列 + RGB565 フレームバッファへの AF/顔枠直接描画 | 最高 FPS・LVGL 負荷最小だが、枠は角丸なしの単純な矩形線に限定される | 不採用 |
| **案 B** | **デュアルコア並列 + 固定プール LVGL ウィジェットによる AF/顔枠オーバーレイ（フル機能一括）** | 毎フレームの LVGL 座標更新コストはあるが、角丸・透過・色分け等の表現力が高く、UI 層で統一管理できる | **採用（ユーザー選択）** |
| 案 C | 2 段階実装（まずライブビュー疎通のみ → 後から OSD・枠を追加） | 実機検証は早いが初回ビルドで OSD・枠が使えない | 不採用 |

**案 B のパフォーマンス最適化方針**:
- AF/顔/トラッキング枠の LVGL ウィジェットは **固定プール（最大 16 個）をアプリ起動時に事前生成** し、毎フレームの `lv_obj_create` / `lv_obj_delete` を禁止する。
- Core 1 がデコード＋1:1 クロップを完了した RGB565 スロット番号と、同じフレームに紐づく `FocalFrameInfo` 配列をペア（`LiveFramePacket`）にしてロック付きで受け渡し、LVGL タイマー内の **単一レンダーティックで `lv_image_set_src()` と全枠ウィジェットの座標・表示状態を同時更新** することで、映像と枠の 1 フレームズレを防ぐ。

---

## 4. ハードウェア・システム制約

- **MCU / メモリ**: ESP32-S3R8（240MHz デュアルコア）、512KB 内部 SRAM、8MB Octal PSRAM、32MB Flash（`factory` 6MB、現行空き約 2.0MB / 33%）。
  - すべての大容量バッファ（PTP-IP 受信バッファ `PSRAM_RX_CAP = 256 KB`、メールボックス/フォールバック/デコーダローカル JPEG 各 `PSRAM_MB_CAP = 256 KB`、デコード用中間 RGB565 バッファ `_dec_buf` 自動ダウンスケールにより約 `650〜700 KB`、表示用 466×466 RGB565 ダブルバッファ `434,312 B × 2 ≈ 869 KB`、OVL 参照用 `_ref_rgb565` 424 KB + `_ref_edge` 217 KB）は **必ず `MALLOC_CAP_SPIRAM`** へ確保し、アプリ `close()` 時に即座に解放する。
  - Wi-Fi / LWIP 動作中の内部 SRAM 圧迫を避けるため、`av_dec_task` のスタック（16 KB）および SSDP の受信バッファ（`rx[768]`）も PSRAM へ退避する。
- **ディスプレイ / LVGL**: 466×466 真円 CO5300、LVGL 9、`orb_sys` 共有テーマ（`DESIGN_SYSTEM.md` v2 準拠）。
  - `App::Config` は `Photo` と同じ完全フルスクリーン構成（`status_bar_visual_mode = HIDE`, `navigation_bar_visual_mode = HIDE`, `enable_navigation_gesture = 0`）。
  - 通常の UI カード・ボタン・モーダルは `border_width = 0` を厳守。**AF/顔/トラッキング枠ウィジェットのみ撮影用レチクル（中抜き枠）として `bg_opa = LV_OPA_TRANSP`, `border_width = 2`, `radius = 4` を例外適用**する。
  - 単一ビュー排他管理 `showView(ViewId)` と全画面純黒背景（`LV_OPA_COVER #000000`）で残像を防止する。
- **省電力抑止 & ハードウェアスリープ連携**:
  - ライブビュー接続中は `orb_sys::setPowerSaveInhibit(true)` を設定し自動スリープを抑止、切断・アプリ終了時に必ず `false` へ戻す。
  - 起動時に `orb_sys::registerPreSleepCallback(&AlphaViewUi::onPreSleep, this)` を登録（`destroy()` で `nullptr` 解除）し、ユーザーが手動スリープ（BOOT ボタン → コーション Yes）を実行した際、`orb_sys` が `wifiStaDisconnect()`（`esp_netif_destroy_default_wifi()`）を呼ぶ前に `_lv_img` クリア・`VIEW_CONNECT` 遷移・`_ctrl.stop(false)`（PTP-IP ソケットとワーカータスクの完全終了）を完了させる。復帰後は `Connect` / Wi-Fi 変更時に `reconnect()` から自動 `start()` で再接続する。
- **HUD 描画 & サブビューの内部 SRAM 制約（`wifi out of ram` 再発防止）**:
  - `LV_USE_CLIB_MALLOC=y` + `SPIRAM_MALLOC_ALWAYSINTERNAL=512` 下では小規模な `lv_obj_t` がすべて内部 SRAM を消費する。
  - `begin()` で事前生成して常駐させるのは **`VIEW_CONNECT` と `VIEW_LIVE` のみ** とし、`VIEW_GALLERY`・`VIEW_SETTINGS`・`VIEW_WIFI_LIST`・`VIEW_WIFI_PASS`・`VIEW_IP_INPUT` は **`showView()` 遷移時に遅延生成し、離脱時に `lv_obj_delete_async()` で即破棄** する（機能追加しても Wi-Fi 初期化時の内部 SRAM を圧迫しない構造を維持）。
  - ライブビュー HUD の黒縁取りテキストは、複数 `lv_label` の重ね配置（内部 SRAM 圧迫により Wi-Fi `r=2`/`r=4` を誘発）を禁止し、単一 `lv_label`（`pad_all = 1`）＋ `LV_EVENT_DRAW_MAIN_BEGIN` 4 方向黒縁描画（`OutlinedLabel`）＋ ダーティテキストキャッシュで実装する。
- **Wi-Fi STA ライフサイクル・`orb_sntp` 排他・NVS 分離（設計判断）**:
  - `AlphaViewUi::begin()` で **`orb_sys::setForegroundWifiBusy(true)`**、`destroy()` で **`false`** を設定し、起動/復帰直後にバックグラウンドで動く `orb_sntp` がアクティブな PTP-IP ソケット配下の Wi-Fi/netif を `wifiStaDisconnect()` で破棄してしまうパニック再起動を完全に防止する。
  - `AlphaView` 専用の NVS 名前空間 `"alphaview"` に、カメラ用 Wi-Fi 資格情報（`cam_ssid`, `cam_pass`）、前回接続 IP（`cam_ip`）、および表示・OVL 設定（`osd_on`, `frames_on`, `lv_qual`, `ovl_mode`, `ovl_opa`, `ovl_eth`, `ovl_ecol`）を保存する。これにより `orb_sys` の共有ホーム Wi-Fi 優先リスト（SNTP 時刻同期や Google フォト同期用）を汚染しない。
  - **起動時**: `"alphaview"` に `cam_ssid` が保存されていれば自動接続を試みる。未保存の場合は現在の STA 接続をそのまま利用（未接続なら `orb_sys::wifiStaConnectSaved()` を試行し、繋がらなければ `VIEW_CONNECT` で Wi-Fi 選択を案内）。
  - **終了時（`Home`）**: `CloseSession(0x1003)` → TCP 切断 → `setPowerSaveInhibit(false)` → `orb_sys::wifiStaDisconnect()` を実行し、バッテリー消費と他アプリ（`Photo` SoftAP 等）との競合を防ぐ。
  - **パスワード入力 UI**: `brookesia_app_settings` を改変せず、`brookesia_app_alphaview` 内に軽量な `lv_keyboard`（英数字・記号切替対応）を自己完結実装して、アプリ内から直接カメラ AP（`DIRECT-xxxx` 等、WPA2-PSK）へ接続可能にする。
- **実機 UI 言語（設計判断）**: `AlphaView` の実機 UI 文言・OSD はすべて **ASCII（英語）統一** とする（`orb_sys` の 292 文字日本語フォント再生成を避け、カメラ用語 `AF-C` / `ISO` / `OSD` / `Frames` の視認性を最大化）。
- **編集禁止範囲**: `brookesia_core/`・`main/CMakeLists.txt`・`main/idf_component.yml` は変更しない。新規コードは `components/brookesia_app_alphaview/` へ隔離する（`orb_sys` へ最小限の STA ゲートウェイ IP 取得ヘルパーが必要な場合のみ `orb_sys` へ追加）。

---

## 5. システムアーキテクチャとモジュール構成

```text
components/brookesia_app_alphaview/
├── CMakeLists.txt
├── esp_brookesia_app_alphaview.hpp / .cpp   # Brookesia App 登録 ("AlphaView")
├── assets/
│   └── icon_alphaview_112_112.c             # 112x112 ランチャーアイコン
├── ptp/
│   ├── ptpip_transport.hpp / .cpp           # TCP 15740 Command/Event + パケット送受信
│   ├── ssdp_discovery.hpp / .cpp            # UDP 239.255.255.250:1900 M-SEARCH + dd.xml 解析
│   ├── sony_ptp_client.hpp / .cpp           # ハンドシェイク・GetObject ループ・0x9209 ポーリング
│   ├── liveview_parser.hpp / .cpp           # LiveView Dataset (JPEG + FocalFrameInfo) 解析
│   └── sony_prop_parser.hpp / .cpp          # 0x9209 プロパティ (SS/F/ISO/EV/Bat/Remain/AF等) 解析
├── pipeline/
│   ├── alphaview_controller.hpp / .cpp      # デュアルコア調停・NVS 永続化・PWR/カメラ側シャッター自動保存
│   └── liveview_decoder.hpp / .cpp          # Core 1: esp_new_jpeg 自動ダウンスケール・1:1 クロップ・Ghost/Sobel Edge 合成
├── storage/
│   └── alphaview_gallery.hpp / .cpp         # /littlefs/alphaview/ 専用ストレージ（最大 200 枚・原子的保存・最古削除）
└── ui/
    └── alphaview_ui.hpp / .cpp              # showView() 遅延生成/破棄管理・4 段 HUD・2 段ドック・Gallery/Settings/Wi-Fi/IP UI
```

### デュアルコア・タスク設計
- **Core 0 (`av_ptp_task`, 優先度 4, スタック 8KB)**:
  - Wi-Fi 接続確認 → SSDP 探索（最大 3 秒）→ 見つからなければ NVS 前回 IP / STA ゲートウェイ IP へ TCP 接続。
  - PTP-IP `Init Command Request`（固定 16B GUID + UTF-16LE Friendly Name `"AlphaView"`）→ `Init Event Request` → `OpenSession` → `SDIO_Connect(1,2,3)` + `SDIO_GetExtDeviceInfo(0x012C)`。
  - `SDIO_GetAllExtDevicePropInfo(0x9209)` 初回全取得（`Live View Status 0xD221 == 0x01` 確認）→ `GetObjectInfo(0xFFFFC002)` 1 回実行。
  - メインループ:
    - 前回 `GetObject` 開始から 33ms 未満なら残りを `vTaskDelay` で待機。
    - `GetObject(0xFFFFC002)` を取得し、`Access_Denied (0x200F)` またはデータ長 0 の場合は 20ms 待ってリトライ。
    - 受信した `LiveView Dataset` から JPEG 範囲と `FocalFrameInfo` を抽出し、最新の 1 フレームだけをデコード用メールボックス（古い未処理フレームは上書きドロップして低遅延を維持）へ投入。
    - 500ms ごとに `SDIO_GetAllExtDevicePropInfo(0x9209, param1=1 差分取得)` を実行し、OSD 状態構造体を更新（差分取得でエラー時は全取得へフォールバック）。あわせて `0xD215` / `0xD249` からカメラ本体側のシャッター撮影を検知し自動保存する。
    - `LV QUALITY` 変更時は `0xD26A` に 2 値（`0x01=Low`, `0x02=High`）のみを送信する。
- **Core 1 (`av_dec_task`, 優先度 3, PSRAM スタック 16KB)**:
  - メールボックスから最新 JPEG + `FocalFrameInfo` を受け取り、`esp_new_jpeg` で PSRAM 中間バッファへ RGB565_LE デコード（`out_len > 900 KB` かつ短辺 `> 480 px` 時は短辺 `472 px` へ自動ダウンスケール）。
  - ソース解像度 `(src_w, src_h)` から中央正方形 `S = min(src_w, src_h)`, `crop_x = (src_w - S)/2`, `crop_y = (src_h - S)/2` を切り出し、最近傍法（整数固定小数点マップ）で非アクティブ側の 466×466 RGB565 スロットへ高速リサイズ（OVL 有効時は同一ループ内で Ghost / Sobel Edge を直接合成）。`VIEW_GALLERY` 表示中（`_gallery_active == true`）はスロット競合防止のためデコードを一時停止する。
  - 同時に `FocalFrameInfo` の各枠を 466×466 座標系へ変換して `UiSnapshot` へ格納し、表示スロットをフリップして UI へ通知。
- **LVGL タスク (`lv_timer` 30ms 周期)**:
  - 新しい `RenderedFrame` が到着していれば、1 回の LVGL コールバック内で：
    1. `_lv_img` の `lv_image_dsc_t.data` を最新スロットへ切替＋`lv_obj_invalidate(_lv_img)`
    2. 固定プール 16 個の枠ウィジェットの `pos / size / border_color / HIDDEN` を一括更新
  - OSD 状態が更新されていれば上下の OSD ラベルテキストを更新。

---

## 6. 1:1 センタークロップ座標変換と枠表示仕様

### 座標変換式
Sony `FocalFrameInfo` の各ブロック（`FocusFrame` / `FaceFrame` / `TrackingFrame`）は、ライブビュー全体（幅 `W` × 高さ `H`、通常 3:2）に対する分母 `X_Denom`, `Y_Denom` と各枠の `X_Num`, `Y_Num`, `Width`, `Height` を持つ。

1. フルフレーム上の正規化座標・サイズ（`[0.0, 1.0]`）:
   - `nx = X_Num / X_Denom`, `ny = Y_Num / Y_Denom`
   - `nw = Width / X_Denom`, `nh = Height / Y_Denom`
   （※Sony PTP 仕様の `X_Num, Y_Num` は枠の**中心座標**か**左上座標**かを実装時に `FocalFrameInfo` 構造体仕様に従って正確に適用し、中心基準の場合は `x0 = nx - nw/2, y0 = ny - nh/2` とする）
2. 1:1 中央正方形クロップ領域（`S = min(W, H)`, `crop_x = (W - S) / 2`, `crop_y = (H - S) / 2`）から 466×466 画面座標へ変換:
   - `scale = 466.0f / S`
   - `sx = (nx * W - crop_x) * scale`
   - `sy = (ny * H - crop_y) * scale`
   - `sw = (nw * W) * scale`
   - `sh = (nh * H) * scale`
3. 範囲外クリッピング:
   - 変換後の矩形が `[0, 466] × [0, 466]` と全く交差しない場合は非表示（`LV_OBJ_FLAG_HIDDEN`）。
   - 部分的に交差する場合は `[0, 466]` へクランプし、幅または高さが `4 px` 未満なら非表示。

### 枠の色分け（視認性重視）
- **合焦済み AF / 顔 / トラッキング枠（Focused）**: 緑 `#22C55E`（2px）
- **選択中 / AF ターゲット顔枠（AF_TargetFace / SelectedFace）**: 白 `#FFFFFF` または アンバー `#F59E0B`（2px）
- **トラッキング枠（TrackingFrame）**: スカイブルー `#38BDF8`（2px）
- **未合焦 / 検出のみの顔・AF 枠**: 控えめな白 `#E4E4E7`（不透明度 70%、2px）

---

## 7. OSD・UI 画面遷移仕様

### ビュー構成（`showView(ViewId)` による単一排他）
1. **`VIEW_CONNECT`**: 接続待機・探索・エラー画面
   - 現在の Wi-Fi 接続状態（SSID / IP）、カメラ探索状態（SSDP 探索中 / ペアリング待機中 / エラー詳細）を表示。
   - ペアリングが必要な場合は `"Press OK on camera"` ガイドを表示。
   - アクションボタン: `Connect`（再接続）、`Wi-Fi / IP`（接続先設定へ）、`Home`（ランチャーへ戻る）。
2. **`VIEW_LIVE`**: 466×466 フルスクリーン ライブビュー画面（詳細レイアウトは [UI.md](UI.md) 参照）
   - 最背面: `466×466` ライブビュー `lv_image`（OVL 有効時は Ghost / Sobel Edge 合成済み）
   - 中間層: 固定プール 16 個の AF/顔/トラッキング枠ウィジェット（`OSD` ON かつ Settings 内 `Frames` ON 時のみ表示）
   - OSD 層（全項目 **最小 `20px` 以上**、`OutlinedLabel` 単一ラベル黒縁取り＋上下薄グラデーション補助幕）:
     - **上部 HUD**: 1 行目＝バッテリー（アイコン＋`%`）＋残り撮影可能枚数 / 2 行目＝カメラアイコン＋露出モード（`M`/`A`/`S`/`P`）＋フォーカスモード（`AF-C` 等）＋フォーカスエリア短縮（`WIDE` 等）
     - **下部 HUD**（ドック表示中は自動非表示）: 1 行目＝`SS`・`F値`・`露出補正`（`0.0` 時は `±0.0`）・`ISO` / 2 行目＝`WB` 短縮＋`DRO`（`0xD201`）
   - **タップ時オーバーレイドック**（2 段大型配置、各 `54×54 px`、6 秒無操作または再タップで自動非表示）:
     - 上段 3 ボタン（`gap = 24 px`）: `OSD` / `OVL`（純粋な ON/OFF トグル、未設定時はトースト表示） / `Gallery`（`VIEW_GALLERY` 再生モード）
     - 下段 2 ボタン（`gap = 64 px`）: `Settings`（`VIEW_SETTINGS`） / `Home`（ローズ危険色、`CloseSession` → 切断 → `notifyCoreClosed()`）
3. **`VIEW_GALLERY`**: AlphaView 専用（`/littlefs/alphaview/`）画像ビューア（遅延生成・離脱時破棄、左右スワイプ＋`<`/`>` 対応）
   - `BROWSE`（再生モード）: `[Back]` / `[Delete]`（確認モーダル付き）。`Use` ボタン非表示。
   - `PICK_REF`（OVL 参照選択モード）: ゴミ箱非表示、中央タップまたは `[Use]` で即参照設定し `VIEW_LIVE` へ復帰。
4. **`VIEW_SETTINGS`**: 接続・表示・オーバーレイ設定画面（縦スクロール可、`pad_bottom = 84 px`、遅延生成・離脱時破棄）
   - `CAMERA` カード: 接続先カメラ IP 表示、Wi-Fi 選択、Set IP、SSDP 再探索
   - `DISPLAY` カード: `OSD` ON/OFF、`Frames` ON/OFF、`LV QUALITY`（`Low` / `High` 2 値）
   - `OVERLAY` カード: `OVL IMAGE`（`Select` / `Clear`）、`OVERLAY MODE`（`Ghost` / `Edge`）、`OPACITY`（`25%`/`50%`/`75%`）、`EDGE SENS`（`Low`/`Mid`/`High`）、`EDGE COLOR`（`Yellow`/`Red`/`Cyan`/`White` 2×2）
   - `STATUS` カード: 接続中のカメラ詳細（WB / フォーカスエリア / 解像度 / 実測 FPS）
   - 下部固定の戻るボタン（`arrow-left`）

---

## 8. 実装完了メモ・将来拡張ポイント

- v1 の全要件（Wi-Fi Direct / ルーター接続・PTP 3 全 481 プロパティ対応・1:1 魚眼ライブビュー・自動ダウンスケール対応 `LV QUALITY`・4 段 20px 以上 HUD・PWR/カメラ側シャッター自動保存・独立ギャラリー・Ghost/Sobel Edge オーバーレイ・`orb_sntp` 排他）は実装・実機検証済み。
- 将来拡張ポイント: `SDIO_SetExtDevicePropValue (0x9205)` によるカメラ露出設定変更（F 値 / SS / ISO / 露出補正）、および `VIEW_GALLERY` からの PC 転送連携。
