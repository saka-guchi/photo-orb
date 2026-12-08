# Photo アプリ 実機 UI 仕様書 (`docs/apps/photo/UI.md`)

本ドキュメントは、`Photo` アプリの実機（466×466 円形 AMOLED / LVGL）における **UI 仕様正本（v2 統合デザイン準拠）** です。共通カラー・枠線禁止・4 段階フォント・Lucide アイコン・円形セーフゾーン・単一ビュー排他管理は [DESIGN_SYSTEM.md](../../system/DESIGN_SYSTEM.md) に従い、機能仕様・HTTP API・`PORB` フォーマット・Web アップローダー仕様は [SPEC.md](./SPEC.md) を参照してください。

---

## 1. 概要・実装マッピング

| 項目 | 値 / パス |
| :--- | :--- |
| **アプリ名（ランチャー / 空き画面）** | **`Photo`**（`APP_NAME = "Photo"`） |
| **コンポーネント / 実装ファイル** | `examples/esp-idf/03_esp-brookesia/components/brookesia_app_photo/`<br>(`esp_brookesia_app_photo.hpp`, `esp_brookesia_app_photo.cpp`, `ui/photo_ui.hpp`, `ui/photo_ui.cpp`) |
| **クラス / 名前空間** | `esp_brookesia::apps::PhotoApp` / `photo_app::PhotoUi` |
| **ランチャーアイコン** | `icon_photo_112_112`（ページ `0`） |
| **SoftAP SSID（互換維持）** | `PhotoOrb-XXXX`（プレースホルダ初期ラベル `"PhotoOrb-0000"`） |
| **`App::Config` 種別** | **没入フルスクリーン型**（`status_bar_visual_mode = HIDE`, `navigation_bar_visual_mode = HIDE`, `enable_navigation_gesture = 0`） |

> **互換 & 移行メモ:** SoftAP SSID（`PhotoOrb-XXXX`）、`/api/status` の `"device": "PhotoOrb"`、NVS 名前空間 `"photo_orb"`、および `PORB` フレーム仕様は既存アップローダー互換のため維持する。実機 UI コードは本仕様（v2 統合デザイン）へ順次移行する。

---

## 2. 単一ビュー排他管理 (`show_view(ViewId)`) と状態遷移

### 2.1 独立ルートビュー一覧

すべての画面・オーバーレイ・設定メニュー・確認モーダルは独立したルートコンテナ（`466 × 466`）として生成し、必ず単一の遷移関数 `show_view(ViewId)` を通じて排他的に切り替える。非表示ビューには必ず `LV_OBJ_FLAG_HIDDEN` を付与し、文字重なりや残像をゼロにする。

| ViewId | コンテナ概要 | 背景 / 不透明度 | 役割 |
| :--- | :--- | :--- | :--- |
| **`VIEW_EMPTY`** | 全画面純黒コンテナ | `#000000`, `LV_OPA_COVER` | 写真 0 枚時のホーム画面（`Add Photos` / `home`） |
| **`VIEW_PHOTO`** | 写真表示＋外周リング＋（オーバーレイ時のみ表示の）枚数ピル・Exif 3 行・3 ボタン操作ドック＋破損フォールバック | 写真全面 (`#000000`) ＋オーバーレイ部下部暗幕グラデーション | 通常閲覧（Orb View）およびタップ重畳操作画面 |
| **`VIEW_PHOTO_SETTINGS`** | 全画面純黒コンテナ＋中央幅 `312 px` 縦積みメニュー | `#000000`, `LV_OPA_COVER` | 歯車（`settings`）押下後の Photo 設定メニュー |
| **`VIEW_PHOTO_MOTION`** | 全画面純黒コンテナ＋中央幅 `312 px` 縦積みモーション設定 | `#000000`, `LV_OPA_COVER` | IMU 表現モード（`OFF` / `視差` / `水平維持` / `視差+水平`）設定 |
| **`VIEW_CONFIRM_DELETE`** | 暗幕背景＋無枠確認カード | `#000000` @ `LV_OPA_80` + `#18181B` (`r=22`, `border=0`) | 表示中 1 枚の削除確認モーダル |
| **`VIEW_CONFIRM_DELETE_ALL`** | 暗幕背景＋無枠確認カード | `#000000` @ `LV_OPA_80` + `#18181B` (`r=22`, `border=0`) | 全写真削除確認モーダル（確認必須） |
| **`VIEW_TRANSFER`** | 全画面純黒コンテナ＋赤道帯 `368 px` QR・2 桁コード並列レイアウト | `#000000`, `LV_OPA_COVER` | Wi-Fi SoftAP 転送・追加モード（案 A ベース） |
| **`VIEW_GOOGLE_SYNC`** | 全画面純黒コンテナ＋進捗カード（`#18181B`, `lv_bar`）＋下部取消/戻りボタン | `#000000`, `LV_OPA_COVER` | Google フォト共有アルバム同期の進捗・エラー案内画面 |

### 2.2 状態遷移図

```mermaid
stateDiagram-v2
    [*] --> VIEW_EMPTY : 起動時 0 枚
    [*] --> VIEW_PHOTO : 起動時 1 枚以上

    state VIEW_PHOTO {
        [*] --> CleanView
        CleanView --> OverlayOpen : タップ (|dx|<15, |dy|<15)
        OverlayOpen --> CleanView : 背景タップ / 8s 自動消去 / handleBack()
    }

    OverlayOpen --> VIEW_PHOTO_SETTINGS : [settings] ボタン
    VIEW_PHOTO_SETTINGS --> VIEW_PHOTO : [arrow-left] / handleBack()
    VIEW_PHOTO_SETTINGS --> VIEW_PHOTO_MOTION : [Motion]
    VIEW_PHOTO_MOTION --> VIEW_PHOTO_SETTINGS : [arrow-left] / handleBack()

    VIEW_PHOTO_SETTINGS --> VIEW_TRANSFER : [Add Photos]
    VIEW_EMPTY --> VIEW_TRANSFER : [Add Photos]

    VIEW_PHOTO_SETTINGS --> VIEW_CONFIRM_DELETE : [Delete Photo]
    VIEW_PHOTO_SETTINGS --> VIEW_CONFIRM_DELETE_ALL : [Delete All]

    VIEW_CONFIRM_DELETE --> VIEW_PHOTO_SETTINGS : [x] Cancel / handleBack()
    VIEW_CONFIRM_DELETE --> VIEW_PHOTO : [check/trash] 確定 (残 >= 1 枚)
    VIEW_CONFIRM_DELETE --> VIEW_EMPTY : [check/trash] 確定 (残 0 枚)

    VIEW_CONFIRM_DELETE_ALL --> VIEW_PHOTO_SETTINGS : [x] Cancel / handleBack()
    VIEW_CONFIRM_DELETE_ALL --> VIEW_EMPTY : [check/flame] 確定 (全削除)

    VIEW_TRANSFER --> VIEW_PHOTO : [arrow-left] / Web 停止 / handleBack() (写真 >= 1 枚)
    VIEW_TRANSFER --> VIEW_EMPTY : [arrow-left] / Web 停止 / handleBack() (写真 0 枚)

    OverlayOpen --> [*] : [home] -> notifyCoreClosed()
    VIEW_EMPTY --> [*] : [home] -> notifyCoreClosed()
```

### 2.3 `show_view()` 排他表示 & 残像防止ルール

| 遷移先 ViewId | 背後写真 (`_img_obj`) 扱い | 必須処理 |
| :--- | :--- | :--- |
| **`VIEW_PHOTO`** | 有効写真を表示（デコード失敗時は破損カード表示） | 他全ルートビューに `LV_OBJ_FLAG_HIDDEN`、`VIEW_PHOTO` のみ表示、`lv_obj_invalidate(_screen)` |
| **`VIEW_EMPTY`** / **`VIEW_PHOTO_SETTINGS`** / **`VIEW_TRANSFER`** | **`LV_OBJ_FLAG_HIDDEN` ＋ `lv_image_set_src(_img_obj, nullptr)`** | ルートコンテナを `LV_OPA_COVER #000000` にし、`lv_obj_move_foreground()` ＋ `hideHint()` ＋ `lv_obj_invalidate(_screen)` |
| **`VIEW_CONFIRM_DELETE`** / **`VIEW_CONFIRM_DELETE_ALL`** | （背後の `VIEW_PHOTO_SETTINGS` 状態を保持したまま暗幕を前面表示） | `LV_OBJ_FLAG_HIDDEN` 解除 ＋ `lv_obj_move_foreground()` ＋ `lv_obj_invalidate(_screen)` |

### 2.4 ライフサイクル / `handleBack()` 優先順位

- **`handleBack()`**: `VIEW_CONFIRM_DELETE` / `VIEW_CONFIRM_DELETE_ALL` → `VIEW_PHOTO_SETTINGS`（`VIEW_PHOTO` へ戻す）→ `VIEW_TRANSFER`（サーバー停止して戻る）→ `VIEW_PHOTO` のオーバーレイ非表示、の順に処理して `true` を返す。通常閲覧（`CleanView`）または `VIEW_EMPTY` 時は `false` を返し、`PhotoApp::back()` が `notifyCoreClosed()` でランチャーへ戻る。
- **`onPause()`**: 転送中なら `stopTransferMode()`、オーバーレイ/確認モーダル/設定メニューを閉じてスライドショータイマーを停止。
- **`onResume()`**: `PhotoStore::scan()` を再実行し `_prefs.last_id`（または先頭）を再表示。
- **`destroy()`**: `stopTransferMode()` 実行後、全 `lv_timer_t` を `lv_timer_del()`、PSRAM デコーダバッファ解放、ポインタ全 `nullptr` 化。

---

## 3. 画面別詳細仕様

### 3.1 写真閲覧＆Exif オーバーレイ画面（`VIEW_PHOTO`・案 C ベース）

```text
          ╭─────────────────────────────╮  y = 0
          │    ╭─── (  01 / 12  ) ───╮  │  外周リング: r=223px, 幅 4.5px (#38BDF8 / 10%白)
          │   ╱                       ╲ │  上部ピル: y=28px (#18181B @ 80%)
          │  │                         ││
          │  │       466 x 466         ││  スワイプ: |dx|>=50 && 2|dx|>3|dy|
          │  │      Photo Canvas       ││  タップ: |dx|<15 && |dy|<15 でオーバーレイ切替
          │  │                         ││
          │  │ FUJIFILM X-T5           ││  Exif 3行ワイド (左右余白 48px -> 幅 370px)
          │  │ 23mm · f/2.0 · 1/500 ·160│ bottom = 126px (下部暗幕グラデーション上)
          │  │ 2026-05-12  Kyoto walk  ││  日付 (#A1A1AA) + メモ (#38BDF8)
          │   ╲ (play) (sett) (home)  ╱ │  最下部3ボタン: bottom=58px, 46x46px×3, gap=18px
          ╰─────────────────────────────╯  y = 466
```

- **外周進捗リング (`lv_arc`)**:
  - 中心 `(233, 233)`、半径 **`223 px`**（装飾例外）、太さ **`4〜5 px`**（設計 `4.5 px`）。
  - 背景トラック: `#FFFFFF` @ `LV_OPA_10`、進捗アーク: `#38BDF8`（スライドショー ON かつオーバーレイ閉/開に応じて残り秒数を滑らかに更新。スライドショー OFF 時は非表示または 0%）。
- **上部インジケーター（`y = 28 px`）**（オーバーレイ表示時）:
  - ゼロ埋め枚数表記（例: `01 / 12`、`Meta: 10–12 px #FFFFFF`）のみを半透明無枠ピル（`#18181B` @ `LV_OPA_80`, `radius = LV_RADIUS_CIRCLE`, `border_width = 0`）内に表示。
- **Exif 3 行ワイドレイアウト**（オーバーレイ表示時、左右マージン **`48 px`** → 最大幅 `370 px`、`bottom = 126 px`、下部暗幕グラデーション上）:
  1. **`Title`**（`18〜20 px #FFFFFF`, `LV_LABEL_LONG_DOT`）: カメラ機種名（`m.camera`）
  2. **`Spec`**（`12 px #E4E4E7`, `LV_LABEL_LONG_DOT`）: `焦点距離 · F値 · シャッター速度 · ISO`（`m.focal_length`, `m.aperture`, `m.shutter`, `m.iso` を区切り結合。フォントに中黒がない場合は ASCII `|` で結合）
  3. **`Meta`**（`10〜12 px`）: `撮影日時`（`#A1A1AA`）＋ `メモ`（**メモのみ `#38BDF8`**）
  - ※ Exif 全項目空のときは 3 行を隠し、最小限の `Meta`（`"No Exif Data"`, `#A1A1AA`）を表示。
- **最下部 3 ボタン操作ドック**（オーバーレイ表示時、`bottom = 58 px`、真円 `46 × 46 px` × 3、`gap = 18 px`、`border_width = 0`）:
  - **左**: スライドショー再生 / 一時停止（`play` / `pause` アイコンのみ。OFF 時 `#27272A`、ON 時 `#0EA5E9`）
  - **中**: Photo 設定メニューへ遷移（`settings` アイコンのみ、`#27272A`）→ `show_view(VIEW_PHOTO_SETTINGS)`
  - **右**: ランチャーホームへ戻る（`home` アイコンのみ、`#27272A`）→ `notifyCoreClosed()`
- **操作・タイマー・フォールバック**:
  - **外周ダイヤル回転**（Exif 非表示・写真表示中のみ）: 中心 `(233, 233)` からの距離 `155 <= r <= 233 px` の外周リングでタッチ開始し、円周方向へ `6°` 以上ドラッグするとリアルタイムに写真を回転（`manual_rot_offset`）。指を離すと、水平維持（Portal / 縦持ち自動）有効時は約 `300 ms` で現実の水平へ滑らかに戻り、水平維持 OFF 時は離した角度を保持する（写真切替・設定変更でリセット）。
  - オーバーレイ表示中も背景領域の左右スワイプ（`|dx| >= 50 && 2|dx| > 3|dy|`）で前後の写真へ切り替え可能（Exif・枚数表示を即時更新し、8 秒タイマーをリセット）。
  - オーバーレイは操作なし **`8000 ms`** で自動消去（操作のたびリセット）、表示中はスライドショータイマーを一時停止。
  - 初回正常表示時のみ下部ヒントピル（`"Swipe: Next | Tap: Menu"`, `#18181B @ LV_OPA_90`, `border_width = 0`, `radius = LV_RADIUS_CIRCLE`）を `3500 ms` 表示。
  - デコード失敗時は中央に無枠カード（`#18181B`, `r=22`, `border_width = 0`）で `"Corrupted Image"`（`#FDA4AF`）＋ `"ID: %s"`（`#A1A1AA`）を表示。スライドショー中に全件連続失敗した場合は自動停止。

### 3.2 Photo 設定メニュー（`VIEW_PHOTO_SETTINGS` — 歯車押下後）

```text
          ╭─────────────────────────────╮
          │   ┌─────────────────────┐   │  中央幅 312 px 縦積み (gap >= 14px)
          │   │ [timer] Interval    │   │  #18181B, r=22px, border=0
          │   │ (5s)(10s)(30s)(60s) │   │  高さ 44px×4, 選択中 #0EA5E9
          │   └─────────────────────┘   │
          │  ( [image-plus] Add Photos )│  312 x 48 px, #0EA5E9, r=CIRCLE
          │                             │
          │  ([trash-2] Delete Photo)   │  2列並列 gap=12px, h=46px
          │  ([flame]   Delete All)     │  (--orb-danger: #360E15 / #FDA4AF)
          │                             │
          │          ( <- )             │  46 x 46 px, #27272A, arrow-left のみ
          ╰─────────────────────────────╯
```

- **中央カラム**: 幅 **`312 px`**、縦ギャップ **`14 px`**、`#000000` 背景。
  1. **切替間隔カード**（`#18181B`, `radius = 22 px`, `border_width = 0`, `pad_all = 14`）:
     - 見出し: `timer` アイコン ＋ `"Interval"` のみ（選択状態と重複するため右上に現在秒数の数値ラベルは置かない）。
     - 4 段階ピルボタン: `5s` / `10s` / `30s` / `60s`（各高さ **`44 px`**, `radius = LV_RADIUS_CIRCLE`, 選択中 `#0EA5E9`, 未選択 `#27272A`）。即時 `PhotoStore::savePrefs()` 保存＆タイマー同期。
  2. **Motion 設定ボタン**: 幅 **`312 px` × 高さ `46 px`**、`radius = LV_RADIUS_CIRCLE`、`#27272A`、`Motion: <Mode>` → `show_view(VIEW_PHOTO_MOTION)`。
  3. **写真追加ボタン**: 幅 **`312 px` × 高さ `48 px`**、`radius = LV_RADIUS_CIRCLE`、`#0EA5E9`、`image-plus` アイコン ＋ `"写真を追加"` / `"Add Photos"`。押下で `show_view(VIEW_TRANSFER)`。
  3.5. **Google フォト同期ボタン**: 幅 **`312 px` × 高さ `46 px`**、`radius = LV_RADIUS_CIRCLE`、`#27272A`、`cloud-download` アイコン ＋ `"Google フォト同期"` / `"Google Photos"`。押下で `VIEW_GOOGLE_SYNC` へ遷移し STA 同期を開始（設定メニュー全体は `LV_DIR_VER` 縦スクロール＋下部固定暗幕グラデーション＋`46×46` `arrow-left`）。
  4. **削除操作グループ**（2 列並列、幅合計 `312 px`、`gap = 12 px`、高さ **`46 px`**、`radius = LV_RADIUS_CIRCLE`、`--orb-danger` 背景＋`#FDA4AF`、通常操作から `>= 12 px` 離隔）:
     - 左: `trash-2` アイコン ＋ `"Delete Photo"` → `show_view(VIEW_CONFIRM_DELETE)`
     - 右: `flame` アイコン ＋ `"Delete All"` → `show_view(VIEW_CONFIRM_DELETE_ALL)`（確認モーダル必須）
  5. **戻り操作（最下部中央）**: 真円アイコンボタン（`46 × 46 px`, `#27272A`, `arrow-left` アイコンのみ）→ `show_view(VIEW_PHOTO)`。

### 3.2.1 Motion 設定サブビュー（`VIEW_PHOTO_MOTION`）

- **中央カラム**: 幅 **`312 px`**、縦ギャップ **`14 px`**、`#000000` 背景（全要素 `border_width = 0`、タップ領域 `>= 46 px`）。
  1. **表現モードカード**（`#18181B`, `radius = 22 px`, `pad_all = 14`）:
     - 見出し: `"モーション"` / `"Motion Mode"`（`Meta`, `#A1A1AA`）
     - 4 択ピルボタン（2×2 グリッド、各 `136 × 48 px`、`gap = 12 px`）: `OFF` / `視差 (Parallax)` / `水平維持 (Portal)` / `視差+水平 (Tilt+Level)`（選択中 `#0EA5E9`、未選択 `#27272A`）。即時 NVS 保存。
  2. **モード説明キャプション**: カード直下に選択中モードの挙動説明（例: `平置き=視差 / 縦持ち=水平`、`Meta` `12 px`, `#A1A1AA`）を表示。
  3. **戻り操作（最下部中央）**: 真円アイコンボタン（`46 × 46 px`, `#27272A`, `arrow-left` アイコンのみ）→ `show_view(VIEW_PHOTO_SETTINGS)`。

### 3.3 削除確認モーダル（`VIEW_CONFIRM_DELETE` / `VIEW_CONFIRM_DELETE_ALL`）

- **暗幕背景**: `#000000` @ `LV_OPA_80`。
- **モーダルカード**: 中央配置、`#18181B`, `radius = 22 px`, **`border_width = 0`**, 幅 `296 px`。
- **メッセージ**:
  - 単体削除: `"Delete this photo?"`（`Title` `#FFFFFF`）＋ 任意で現在 ID/ページ表記（`Meta` `#A1A1AA`）
  - 全削除: `"Delete all %u photos?"`（`Title` `#FFFFFF`）＋ `"Cannot be undone"`（`Meta` `#FDA4AF`）
- **下部 2 ボタン**（真円 **`48 × 48 px`** × 2、`gap = 24 px`）:
  - **左（キャンセル）**: `x` アイコンのみ（`#27272A`）→ `show_view(VIEW_PHOTO_SETTINGS)`
  - **右（実行確定）**: 単体削除時は `trash-2`（または `check`）、全削除時は `flame`（または `check`）、配色 `--orb-danger`（`#360E15` / `#FDA4AF`）。確定後 LittleFS から該当ファイルを削除し、残枚数があれば `VIEW_PHOTO`、0 枚なら `VIEW_EMPTY` へ遷移。

### 3.4 写真 0 枚画面（`VIEW_EMPTY`）

- **背景**: `466 × 466`、`#000000` `LV_OPA_COVER`。
- **中央コンテンツ（幅 `312 px`, `gap = 14 px`）**:
  - アプリタイトル: `"Photo"`（`Title`, `#FFFFFF`）
  - サブメッセージ: `"No Photos"`（`Meta`, `#A1A1AA`）
  - `[Add Photos]` ボタン: 幅 `240〜312 px` × 高さ **`48 px`**、`radius = LV_RADIUS_CIRCLE`、`#0EA5E9`、`image-plus` アイコン ＋ `"Add Photos"` → `show_view(VIEW_TRANSFER)`
- **下部操作**: 真円アイコンボタン（`46 × 46 px`, `#27272A`, `home` アイコンのみ）→ `notifyCoreClosed()`。

### 3.5 写真追加モード（`VIEW_TRANSFER`: QR ＋ 2 桁コード統合画面・案 A ベース）

```text
          ╭─────────────────────────────╮  y = 0
          │      [wifi] PhotoOrb-XXXX   │  Title (#FFFFFF)
          │      http://192.168.4.1     │  Spec (#E4E4E7)
          │ ┌───────────┐ ┌───────────┐ │  y = 145..321 (全幅 368px, gap 16px)
          │ │ ┌───────┐ │ │ [key] Code│ │  左: 176x176px 白カード (r=24, pad=11)
          │ │ │  QR   │ │ │    42     │ │  右: 176x176px #18181B (r=24, border=0)
          │ │ └───────┘ │ │  Waiting  │ │      Hero 68px 数字 + 状態 (#A1A1AA/#38BDF8)
          │ └───────────┘ └───────────┘ │
          │   12 photos | 21.4 MB free  │  Meta (#A1A1AA)
          │            ( <- )           │  46 x 46 px, #27272A, arrow-left のみ
          ╰─────────────────────────────╯  y = 466
```

円形ディスプレイで最も横幅が広い中央赤道帯（`y = 145〜321`、全幅 `368 px`）を活用し、QR と 2 桁認証コードを **切替なしで常時並列表示** する。

- **上部ヘッダー**:
  - `wifi` アイコン ＋ SSID（`"PhotoOrb-XXXX"`, `Title` `#FFFFFF`）
  - URL（`"http://192.168.4.1"`, `Spec` `#E4E4E7`）
- **中央並列エリア**（全幅 **`368 px`**, `gap = 16 px`, `y = 145..321`）:
  - **左カード（`176 × 176 px`）**: `#FFFFFF`、`radius = 24 px`、`pad_all = 11 px`、`border_width = 0`。内部に **`154 × 154 px`** の `lv_qrcode`（黒/白、Quiet Zone ON、ペイロード `"WIFI:T:nopass;S:" + ssid + ";;"`）を描画。
  - **右カード（`176 × 176 px`）**: `#18181B`、`radius = 24 px`、`border_width = 0`。縦中央揃えで以下を表示:
    1. `key-round` アイコン ＋ `"Code"`（`Meta`, `#A1A1AA`）
    2. **2 桁認証コード**: **`Hero`（`68 px` 等幅数字専用フォント、`#FFFFFF`）**
    3. 接続ステータス（例: `"Waiting"` / `"Connected"`, `Meta`, `#A1A1AA` または接続時 `#38BDF8`）
- **下部フッター**:
  - 容量サマリー: `"%u photos | %u.%u MB free"`（`Meta`, `#A1A1AA`）
  - 共通真円戻りボタン: **`46 × 46 px`**、`#27272A`、`arrow-left` アイコンのみ → `stopTransferMode()` 実行後、最新アップロード写真（無ければ `VIEW_EMPTY`）へ遷移。
- **定期更新**: `_transfer_timer`（`1000 ms`）でタイムアウト監視（`server.tick()`）と UI 状態更新を行う。
