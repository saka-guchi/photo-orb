# 円形 466×466 AMOLED 端末 統合 UI デザインシステム (`DESIGN_SYSTEM.md`)

本ドキュメントは、Waveshare `ESP32-S3-Touch-AMOLED-1.75C`（466×466 px 真円 AMOLED / LVGL）上で動作する **全アプリ共通の UI 憲法・デザインシステム正本（v2 統合仕様）** です。既存の `Photo`・`Settings` に加え、今後追加される機能・設定項目・ボタン増設・新アプリ（猫アプリ等）においても、必ず本ドキュメントの数値・ルールを適用してください。

---

## 1. スコープとコードマッピング

| レイヤー | 役割 | コード位置 | 備考 |
| :--- | :--- | :--- | :--- |
| **端末共通基盤 (System)** | 円形 Stylesheet、StatusBar 連動、共有アイコンフォント、省電力/ウェイクシールド、SPI DMA 描画バッファ、NVS 設定、アプリ間ブリッジ | `examples/esp-idf/03_esp-brookesia/components/orb_sys/` (`include/orb_sys.hpp`, `orb_sys.cpp`, `axp2101_monitor.cpp`) | 自作共通コンポーネント |
| **UI フレームワーク** | ランチャー、StatusBar/NavigationBar の器、アプリライフサイクル、ジェスチャー管理 | `examples/esp-idf/03_esp-brookesia/components/brookesia_core/` | **編集禁止（変更しない）** |
| **起動フック** | ディスプレイ初期化、DMA バッファ差し替え、Stylesheet 適用、システムサービス開始、時計タイマー | `examples/esp-idf/03_esp-brookesia/main/main.cpp` | — |
| **LVGL / ビルド設定** | フォント有効化、QR コード有効化、PSRAM / DMA 設定 | `examples/esp-idf/03_esp-brookesia/sdkconfig.defaults` | — |

> **設計原則:** `brookesia_core/` 本体は upstream 互換性維持のため変更しない。端末共通のカスタマイズやテーマ調整はすべてシステム基盤コンポーネント（`orb_sys`）側で吸収する。なお、実機コードは順次本 v2 統合仕様へ移行する。

---

## 2. ディスプレイ・物理ハードウェア制約

| 項目 | 仕様・制約 | 実装根拠 |
| :--- | :--- | :--- |
| **解像度・形状** | 466 × 466 px 真円形 AMOLED（CO5300 QSPI）、中心 `(233, 233)`、半径 `R = 233 px` | `main.cpp`, `orb_sys.cpp` |
| **回転・タッチ座標** | `ESP_LV_ADAPTER_ROTATE_0`、`touch_flags.mirror_x = 1`、`touch_flags.mirror_y = 1` | `main.cpp` |
| **物理ボタン・SD** | `BSP_CAPS_BUTTONS = 0`、`BSP_CAPS_SDCARD = 0`（物理ボタン・SD スロットなし） | `AGENTS.md` |
| **入力方式** | タッチパネル単独操作（すべての画面・戻る・確定・終了操作をタッチ UI で完結させる） | — |

---

## 3. 円形セーフエリア幾何 & 単一ビュー排他管理（残像ゼロ）

### 3.1 円形幾何テーブル

正円 `R = 233 px` における任意の Y 座標（`0 <= y <= 466`）での有効水平幅（弦長）は次の式で与えられる。

$$w(y) = 2 \sqrt{233^2 - (y - 233)^2}$$

| Y 座標 / 領域 | 中心からの距離 `|y - 233|` | 有効水平幅 `w(y)` | 用途・配置ガイド |
| :--- | :--- | :--- | :--- |
| `y = 20` | `213 px` | 約 `189 px` | 上部ベゼル際（`y = 28 px` 付近に半透明枚数ピル等を限定配置可） |
| `y = 32`（StatusBar 中心） | `201 px` | 約 `236 px` | StatusBar 1 クラスタ表示の安全幅目安（テキスト上端 `y = 24 px`） |
| `y = 64`（StatusBar 下端） | `169 px` | 約 `321 px` | `SHOW_FIXED` アプリの描画領域上端（`getVisualArea().y1`） |
| `y = 100` | `133 px` | 約 `383 px` | ヘッダー／上部カード開始推奨帯 |
| `y = 145`（並列カード上端） | `88 px` | 約 `431 px` | Transfer 並列カード帯（`y = 145..321`, 幅 `368 px` で左右余裕約 `31 px`） |
| `y = 233`（赤道） | `0 px` | `466 px` | 最大幅（フルスクリーン画像・全画面スワイプ・赤道帯ワイドカード） |
| `y = 340`（Exif 帯） | `107 px` | 約 `414 px` | Exif 3 行ワイドレイアウト帯（幅 `370 px` で左右余裕約 `22 px`） |
| `y = 408`（下部ドック帯） | `175 px` | 約 `308 px` | 最下部真円ボタン群（中央寄せ `3 × 46 px + gap 18 × 2 = 174 px`） |
| **最大内接正方形** | — | **約 `330 × 330 px`** | `x, y ∈ [68, 398]` に収まる領域 |

### 3.2 円形セーフゾーン配置ルール

1. **主要タップ中心の目安**: 主要な操作ボタンのタップ中心は原則として中心 `(233, 233)` から **半径 `185 px` 以内** に収める。
2. **物理配置限界とベゼル余白**: すべての表示要素は `R = 233 px` の弦幅 `w(y)` 内に収め、**円周ベゼルから `>= 16 px` の余白** を確保する（例: `y = 145..321` の幅 `368 px` 並列カード、`y = 340` の左右マージン `48 px` / 幅 `370 px` Exif 帯）。**外周進捗リング（`r = 223 px`）のみ装飾例外**とする。
3. **縦スクロール上下余白**: 縦スクロール領域（`LV_SCROLL_DIR_VER`）では、上部に **`8 px` 以上**、下部に **`64〜86 px`** のパディングを必ず確保し、最下部タイルが円弧ベゼルおよび固定戻りボタンに隠れないようにする。
4. **四隅配置の禁止**: `LV_ALIGN_TOP_LEFT` / `TOP_RIGHT` / `BOTTOM_LEFT` / `BOTTOM_RIGHT` への操作ボタン・ラベル配置は禁止する。

### 3.3 単一ビュー排他管理（`show_view(view_id)` — 残像ゼロ）

- すべての画面・オーバーレイ・設定メニュー・確認モーダル・調整モーダルは **独立したルートコンテナ** として生成し、必ずアプリ内の **単一遷移関数（`show_view(view_id)`）** を経由して排他的に切り替える。
- 非表示にするすべてのビューコンテナには必ず **`LV_OBJ_FLAG_HIDDEN`** を付与し、前画面の文字重なりや裏画面の透過残像を構造的に防止する。
- 全画面モードをアクティブな `lv_image` の上へ切り替える場合は、不透明純黒背景（`466×466`, `#000000`, `LV_OPA_COVER`）と `lv_image_set_src(..., nullptr)`・`lv_obj_move_foreground(...)`・`lv_obj_invalidate(screen)` を併用する（§8 参照）。

---

## 4. カラー＆サーフェス（枠線禁止ルール）

AMOLED 完全消灯によるベゼル同化と、面コントラスト主体のモダンな視認性を両立するため、以下を全アプリ共通トークンとして厳守する。

| トークン名 | 仕様値 | LVGL 実装表現 | 用途 |
| :--- | :--- | :--- | :--- |
| **`--orb-bg`** | `#000000` | `lv_color_hex(0x000000)` / `LV_OPA_COVER` | 画面背景（AMOLED 完全消灯・ベゼル同化）、StatusBar 背景 |
| **`--orb-surface`** | `#18181B` | `lv_color_hex(0x18181B)` / `LV_OPA_COVER` | カード、タイル、確認モーダル、2 桁コードカード、破損フォールバック（標準角丸 `radius = 22 px`、並列大カード `radius = 24 px`） |
| **`--orb-surface-alt`** | `#27272A` | `lv_color_hex(0x27272A)`（押下時 `0x3F3F46`） | 操作ボタン、未選択ピル、スライダー/スイッチトラック |
| **`--orb-accent`** | `#0EA5E9` | `lv_color_hex(0x0EA5E9)` | プライマリボタン、確定（`check`）ボタン、選択中オプション、アクティブ状態 |
| **`--orb-accent-text`** | `#38BDF8` | `lv_color_hex(0x38BDF8)` | 文字・アイコン強調、外周進捗リング、Exif メモ文字 |
| **`--orb-danger`** | 背景 `rgba(244, 63, 94, 0.22)`<br>文字/アイコン `#FDA4AF` | 背景: `0xF43F5E` @ `LV_OPA_20`（純黒上合成等価 `#360E15` `LV_OPA_COVER`）<br>前景: `0xFDA4AF` | 破壊的操作（`Delete Photo`、`Delete All`、削除確定）、エラー見出し |
| **進捗リングトラック** | `rgba(255, 255, 255, 0.10)` | `0xFFFFFF` @ `LV_OPA_10` | 外周 `lv_arc` の背景リング |
| **テキスト階調** | `#FFFFFF` / `#E4E4E7` / `#A1A1AA` | `0xFFFFFF` / `0xE4E4E7` / `0xA1A1AA` | Hero & Title / Spec / Meta（強調時 `#38BDF8`） |
| **暗幕・グラデーション** | `#000000` 透過 / グラデーション | `0x000000` @ `LV_OPA_80` / `LV_GRAD_DIR_VER` | モーダル背景暗幕、Exif 背面・下部固定戻るボタン下の可読性確保グラデーション |
| **QR カード** | `#FFFFFF` / `#000000` | `0xFFFFFF` / `0x000000` | QR コード白背景角丸カード（`radius = 24 px`）とコードモジュール |

### 枠線・装飾禁止ルール（必須）

- **枠線完全禁止**: すべてのコンテナ、カード、タイル、ボタン、モーダルにおいて **`border_width = 0`** を厳守する。領域の区別は純黒背景（`#000000`）とダークサーフェス（`#18181B` / `#27272A`）の面コントラストのみで行う。
- **影なし**: `shadow_width = 0` を明示する。

---

## 5. タイポグラフィ 4 段階固定 & ASCII・フォント容量方針

### 5.1 テキスト階層（4 段階固定）

無秩序なフォントサイズ追加を禁止し、以下の 4 段階のいずれかのみを使用する（LVGL ビットマップフォントは整数 px のみ対応するため、小数値は記載の整数フォントへ割り当てる）。

| 階層 | 用途 | 設計サイズ | LVGL 実装フォント | ウェイト・書体 | カラー |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Hero** | 2 桁認証コード、個別調整値の大型数値 | `42〜68 px` | `lv_font_montserrat_44` または **カスタム `68 px` 等幅数字専用フォント（`0-9`）** | Bold / 等幅 | `#FFFFFF` |
| **Title** | カメラ機種名、ブロック内の主設定値、画面タイトル | `17〜21 px` | `lv_font_montserrat_18` / `lv_font_montserrat_20` | SemiBold〜Bold | `#FFFFFF` |
| **Spec** | 光学スペック（F 値 / SS / ISO）、URL、説明本文 | `12 px` | `lv_font_montserrat_12`（または `12 px` 等幅） | Regular / 等幅 | `#E4E4E7` |
| **Meta** | 撮影日、セクション見出し、補助ラベル、状態表記 | `10.5〜11 px` | `lv_font_montserrat_10` / `lv_font_montserrat_12` | Regular / 等幅 | `#A1A1AA`（強調 `#38BDF8`） |

> `sdkconfig.defaults` では `LV_FONT_MONTSERRAT_{8,10,12,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44}` が有効化されている（`14` は LVGL 既定有効だが、v2 の 4 段階階層では原則上記 4 段階を使う）。

### 5.2 実機文字セット（ASCII 限定）と日本語フォント容量見積り

日本語対応の可否を検討した容量見積り結果（6 MB `factory` パーティション、現行アプリサイズ `3.33 MB` / 空き `2.83 MB` 前提）：

| 方式 | Flash 容量見積り | 採用判断・理由 |
| :--- | :--- | :--- |
| **フル日本語 TTF（Noto Sans JP 等）+ FreeType** | **約 `4.5〜6.0 MB`** | 残り空き容量（`2.83 MB`）を超過し、`factory`（6 MB）に収まらないため **不可** |
| **JIS 第 1 水準サブセット（約 3,200 字 × 2〜3 サイズ）** | **約 `0.8〜1.5 MB`** | 残り空きの `28〜53%` を占有し、将来の猫アプリ等マルチアプリ拡張や OTA 余地を圧迫するため **不採用** |
| **UI 固定文言のみ超限定サブセット（約 100 字）** | **約 `25〜35 KB`** | 容量は小さいが文言変更のたびに `lv_font_conv` 再生成が必須となり、Exif メモの ASCII 限定と表記不整合が起きるため **v1 では見送り** |

- **確定方針**: 実機 UI の全ラベル・状態文言・Exif 表示は **ASCII（英語）のみ** に統一し、Settings に `Language` タイルは置かない。軽量なカスタム LVGL フォントは **Lucide モノクロアイコンセット（`~15〜20` グリフ、`bpp=4`、約 `3〜5 KB`）** と **Hero `68 px` 数字専用（`0-9`、約 `6〜8 KB`）** のみに限定して組み込む。

---

## 6. ボタン寸法・間隔・Lucide アイコン主体ルール

### 6.1 ヒット領域・間隔・形状

- **最小タップ領域**: すべてのタップ可能要素は **`46 × 46 px` 以上**（最小許容でも **`44 × 44 px`**）。
- **隣接クリアランス**: 隣り合うボタン・タイル・ブロック同士の隙間は **`14 px` 以上**（最小許容でも **`12 px`**）。
- **真円アイコンボタン（`46 × 46 px` / モーダル確定・キャンセル `48 × 48 px`）**: `radius = LV_RADIUS_CIRCLE`、**アイコン単独表示**（文字や絵文字の併記禁止）。
- **カプセル型ピルボタン（高さ `46〜48 px`、一覧選択肢等は最小 `44 px`）**: `radius = LV_RADIUS_CIRCLE`、横パディング **`16 px` 以上**。複数選択肢や誤操作防止の区別が必要な場合のみ、アイコン＋簡潔な英語ラベルを許可する（例: `Add Photos`、`Delete Photo`、`Delete All`、`5s`/`10s`/`30s`/`60s`）。

### 6.2 Lucide Icons 準拠の標準アイコン対応表

「`+ Add`」「`<- Back`」のような記号と文字の意味重複を禁止する。意味が明確な単機能アクションは必ず以下のモノクロアイコンのみで表現し、`components/orb_sys/` に共有フォントまたは共通シンボルとして配置して全アプリから再利用する。

| アクション / 用途 | Lucide アイコン名 | 使用場面の例 |
| :--- | :--- | :--- |
| 戻る | `arrow-left` | Photo 設定戻り、Transfer 戻り、Settings 一覧戻り、閲覧専用モーダル戻り |
| キャンセル / 閉じる | `x` | Settings 個別調整モーダル取消、削除確認モーダル取消 |
| 設定反映（確定） | `check` | Settings 個別調整モーダル確定・保存 |
| 再生 / 一時停止 | `play` / `pause` | Photo スライドショー切替 |
| 設定 | `settings` | Photo 操作ドック中央（Photo 設定へ） |
| ホーム復帰 | `home` | Photo 操作ドック右 / 0 枚画面（ランチャーへ戻る） |
| 切替間隔 | `timer` | Photo 設定の切替間隔カード見出し |
| 写真追加 | `image-plus` | Photo 設定 / 0 枚画面の `Add Photos` ボタン |
| 単体削除 / 全削除 | `trash-2` / `flame` | Photo 設定の `Delete Photo` / `Delete All` ボタン |
| 認証コード / Wi-Fi | `key-round` / `wifi` | Transfer 画面ヘッダー・コードカード、Settings Wi-Fi タイル |
| Settings タイル群 | `sun`, `clock`, `moon`, `battery`, `wifi`, `hard-drive` | Settings 2 列グリッド各タイル（輝度・時計・スリープ・バッテリー・Wi-Fi・ストレージ） |

### 6.3 破壊的操作の隔離ルール

- `Delete All` 等の不可逆な破壊的操作は、通常操作ボタンから **`12 px` 以上** 離し、`--orb-danger`（ローズ系）配色＋**確認ステップ（モーダル）**を必須とする。

---

## 7. システム UI・ランチャー・省電力仕様（`orb_sys`）

### 7.1 円形カスタム Stylesheet（`buildRoundStylesheet()`）

`ESP_BROOKESIA_PHONE_DEFAULT_DARK_STYLESHEET()` をベースに以下を適用する。

- **全体**: `screen_size = 466 × 466`、`display.background.color = #000000`
- **上部ステータスバー (`StatusBar`)**:
  - `visual_mode = SHOW_FIXED`
  - `main.size = 100% × 64 px`、`background_color = #000000`（テキスト上端 `y ≈ 24 px`）
  - `text_font = 16 px`、`text_color = #FFFFFF`
  - **1 クラスタ中央集約**: `area.num = 1`, `size = 100% × 100%`, `layout_column_align = CENTER`, `layout_column_pad = 6`
  - 表示要素: `battery_icon` (`20×20` 白リカラー) + `battery_label` + `wifi_icon` (`20×20` 白リカラー) + `clock`
- **ランチャー (`AppLauncher`)**（2×2＝1 ページ 4 アイコン構成）:
  - `table.default_num = 1`、`table.size = 312 × 312 px`
  - `icon.main.size = 136 × 136 px`、`layout_row_pad = 6`
  - `icon.image.default_size = 88 × 88 px`、`press_size = 80 × 80 px`
  - `icon.label.text_font = 16 px`
  - `indicator.main_size = 100% × 32 px`、`main_layout_bottom_offset = 18 px`

### 7.2 アプリ種別ごとの `App::Config` 標準テンプレート

| パターン | 対象例 | `status_bar_visual_mode` | `navigation_bar_visual_mode` | `enable_navigation_gesture` | 描画領域・終了導線 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **A. 標準ユーティリティ型** | `Settings`、将来アプリ全般 | `SHOW_FIXED` | `HIDE` | `0` | `getVisualArea()` 内（上部 64 px 除く）に描画。下部固定 `arrow-left`（または所定戻り導線）から `notifyCoreClosed()` |
| **B. 没入フルスクリーン型** | `Photo`、観賞用全画面アプリ | `HIDE` | `HIDE` | `0` | `466 × 466` 全域を使用。画面内ドック `home` 等から `notifyCoreClosed()` |

> `enable_navigation_gesture = 1` は `brookesia_core` が下部インジケータバーを強制表示するため **原則常に `0`** とする。

### 7.3 AMOLED スリープ・ウェイクシールド & 低バッテリー減光

`startSystemServices()` で `onPowerSaveTimer`（`500 ms`）と `batteryMonitorTask`（`5000 ms`・AXP2101 I2C）を起動し、全アプリ共通で省電力制御を行う。

| 制御項目 | 条件・しきい値 | 動作 |
| :--- | :--- | :--- |
| **画面スリープ設定** | NVS `sys_cfg/sleep_s` ∈ `{0, 60, 180, 600}`（既定 `180` 秒） | `0` の場合はスリープ無効 |
| **Wi-Fi 動作中の抑止** | `s_wifi_state != StatusBar::WifiState::DISCONNECTED` | 転送モード中（SoftAP 稼働中）はアイドル減光・スリープを行わない |
| **事前減光** | `idle_ms >= dim_ms`（`(sleep_ms > 20s) ? (sleep_ms - 20s) : (sleep_ms / 2)`） | バックライト輝度を `min(base_br, 15)%` へ低下 |
| **スリープ突入** | `idle_ms >= sleep_ms` | 輝度 `0%`、`lv_layer_top()` 上の透明全画面 `s_wake_shield`（`466×466`, `LV_OPA_TRANSP`, `CLICKABLE`）を表示・最前面化 |
| **タッチ復帰** | `s_wake_shield` への `PRESSED` → `RELEASED` | `PRESSED` で輝度即時復帰、`RELEASED` でシールド非表示化（誤タップ吸収） |
| **低バッテリー減光** | `valid && present && !charging && !vbus_in && percent <= 15` | 基準輝度 `base_br` の上限を `25%` に制限 |

---

## 8. LVGL / ハードウェア固有の禁止事項（Do / Don't）

1. **内部 DMA 描画バッファ維持**: `main.cpp` の `phone->begin()` 前に `orb_sys::configureInternalDmaDrawBuffers(disp)` を維持する（24 行 × 466 × 2 B = `22,368 B`, 64B アライン `22,400 B` × 2 本を `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL` に事前確保）。PSRAM のみに戻したり、`buffer_height` を 50 行以上に増やしたりしない。
2. **全画面モード切替時の不透明背景 + `lv_obj_invalidate`**: アクティブな `lv_image` の上へ別フルスクリーン画面（空き画面・転送画面・設定メニュー等）を出す際は、不透明 `#000000 LV_OPA_COVER` コンテナを使用し、`lv_image_set_src(..., nullptr)` ＋ `lv_obj_move_foreground(...)` ＋ `lv_obj_invalidate(screen)` を確実に呼ぶ。
3. **非 LVGL タスクからの UI 更新禁止**: HTTP サーバーやバッテリー監視などの別タスクからは `lv_async_call()` または `LvLockGuard` 経由でのみ LVGL を操作する。
4. **LVGL タスクスタックとタイマー後始末**: `LVGL_TASK_STACK_SIZE = 40 * 1024`（PSRAM スタック）は削減しない。`close()` / `cleanResource()` では作成した `lv_timer_t` を必ず `lv_timer_del()` し、ウィジェット参照を `nullptr` に戻す。
5. **LVGL オブジェクト増殖の禁止（内部 SRAM 保護・Wi-Fi 共存）**: `CONFIG_LV_USE_CLIB_MALLOC=y` + `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=512` の環境では、`lv_obj_t` / `lv_label`（各約 200〜250 B）は **すべて内部 SRAM** から確保される。文字の黒縁取り等を複数 `lv_label` 重ねで実装すると 50〜70 個のオブジェクト増殖（約 15 KB 消費）で Wi-Fi STA の認証/アソシエーション用内部 SRAM が枯渇し `r=2` / `r=4` 切断エラーを誘発する。黒縁取り等の装飾は **単一 `lv_label`（`pad_all = 1`）＋ `LV_EVENT_DRAW_MAIN_BEGIN` での `lv_draw_label()` 描画** を使用すること。
6. **ライブビュー重畳 HUD の最小サイズと CUD 配慮**: 1.75 インチ円形画面上の動的映像重畳テキストは **`16 px` 以上**（主数値 `18〜20 px`）を厳守し、`12 px` 以下の文字を映像上へ配置しない。16×16 モノクロアイコンは細かい内部記号を避け太線シルエットとする。また `lv_obj_set_style_bg_grad()` へ渡す `lv_grad_dsc_t` は必ず `static` 寿命とし、LVGL 9 の不透明度定数は 10% 刻み（`LV_OPA_50`, `LV_OPA_60` 等、`LV_OPA_55` は非存在）を使用する。
7. **ハードウェア Light Sleep 前の通信停止フック必須（`registerPreSleepCallback`）**: `orb_sys::lightSleepWorkerTask()` は `wifiStaDisconnect()` 内で `esp_wifi_deinit()` + `esp_netif_destroy_default_wifi()` を実行する。TCP/UDP ソケットやバックグラウンド通信タスクを持つアプリは、起動時に **`orb_sys::registerPreSleepCallback(cb, ctx)`** を必ず登録（終了時に `nullptr` 解除）し、コールバック内（`bsp_display_lock()` 保持中）で `lv_image_set_src(..., nullptr)` とタスク・ソケット完全停止を完了させてからスリープへ移行させること（未登録だと LWIP/Wi-Fi 競合でパニック再起動する）。

---

## 9. 新規項目・ボタン・アプリ追加時のセルフチェックリスト

機能追加・UI 改修・PR レビュー時は、以下をすべて満たしているか確認すること。

- [ ] すべてのタップ可能ボタンのヒット領域は **`46×46 px`**（最小許容 `44×44 px`）以上か？
- [ ] 隣接するボタン・タイル・ブロック同士の間隔は **`14 px`**（最小許容 `12 px`）以上空いているか？
- [ ] 単機能アクション（戻る・閉じる・確定・再生/一時停止・設定・ホーム等）は **Lucide 準拠モノクロアイコン単独** とし、文字や記号の重複表記をしていないか？
- [ ] すべてのコンテナ・カード・タイル・ボタンで **`border_width = 0`**・`shadow_width = 0` を守っているか？
- [ ] テキストは **4 段階（Hero / Title / Spec / Meta）** と **ASCII のみ** の規定に従っているか？
- [ ] Settings に新項目を追加する場合、2 列グリッド（幅 `304 px`, タイル `145×104 px`, `gap = 14 px`）に合わせ、編集可能項目の調整モーダルに `draft` 保持＋「キャンセル（`x`）」と「設定反映（`check`）」の 2 ボタン（`48×48 px`）を実装したか？
- [ ] 新しい画面・オーバーレイ・モーダルを単一遷移関数（`show_view(view_id)`）に登録し、非表示時に `LV_OBJ_FLAG_HIDDEN` で確実に隠蔽しているか？
- [ ] システムサービスとのデータ受け渡しは特定アプリへ直接依存せず、`orb_sys` のインターフェース経由で連携しているか？
- [ ] Wi-Fi / TCP / UDP 通信を行うアプリでは `orb_sys::registerPreSleepCallback()` を登録し、スリープ前にソケットと通信タスクを完全停止させているか？
- [ ] 映像重畳 HUD テキストは `16 px` 以上であり、装飾のために過剰な `lv_obj_t`（内部 SRAM 消費）を増やしていないか？
