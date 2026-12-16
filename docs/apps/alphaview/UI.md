# AlphaView UI 仕様書 (`docs/apps/alphaview/UI.md`)

[DESIGN_SYSTEM.md](../../system/DESIGN_SYSTEM.md) v2 統合仕様に準拠した、Sony α9III ライブビューアプリ **AlphaView** の画面・レイアウト・操作仕様書です。

---

## 1. Brookesia アプリ設定

- **アプリ名**: `"AlphaView"`
- **ランチャーアイコン**: `icon_alphaview_112_112`（112×112 ARGB8888、ダークレンズ鏡筒＋Sky Blue 魚眼オプティックリング）
- **フルスクリーン設定**:
  - `status_bar_visual_mode = HIDE`
  - `navigation_bar_visual_mode = HIDE`
  - `flags.enable_navigation_gesture = 0`
  - すべての画面遷移・終了（`notifyCoreClosed()`）は明示的なタッチボタンで完結させる。
- **実機文字セット**: ASCII（英語）統一。AlphaView 全画面の最小フォントサイズは **`20px` 以上**（`lv_font_montserrat_20` / `22`、`orb_font_icons_22`）。

---

## 2. ビュー構成（`showView(ViewId)` 単一排他）

| ViewId | 役割 | 背景 |
| :--- | :--- | :--- |
| `VIEW_CONNECT` | 接続待機・SSDP 探索・ペアリング待機（`"Press OK on camera"`）・エラー復帰 | `#000000` `LV_OPA_COVER` |
| `VIEW_LIVE` | 466×466 1:1 魚眼ライブビュー＋アライメントオーバーレイ＋16 枠レチクルプール＋上下 4 段 OSD＋タップ時 2 段大型 5 ボタン下部ドック | `#000000` `LV_OPA_COVER` |
| `VIEW_GALLERY` | AlphaView 専用（`/littlefs/alphaview/`）画像ビューア（`BROWSE` 再生・削除モード / `PICK_REF` OVL 参照選択モードの完全分離、左右スワイプ対応） | `#000000` `LV_OPA_COVER` |
| `VIEW_SETTINGS` | カメラ IP・SSDP 再探索・Wi-Fi 選択・OSD/Frames トグル・LV QUALITY（`Low`/`High`）・オーバーレイ設定（`OVL IMAGE` `Select`/`Clear`・Ghost/Edge・不透明度・感度・色 2×2）・カメラ詳細 | `#000000` `LV_OPA_COVER` |
| `VIEW_WIFI_LIST` | 周辺 2.4GHz Wi-Fi スキャン一覧（カメラ AP `DIRECT-xxxx` やルーター選択） | `#000000` `LV_OPA_COVER` |
| `VIEW_WIFI_PASS` | カメラ Wi-Fi 用 WPA2 パスワード入力（自己完結 `lv_keyboard`） | `#000000` `LV_OPA_COVER` |
| `VIEW_IP_INPUT` | カメラ IP 手動入力（`0-9` / `.` / `BS` 専用キーパッド） | `#000000` `LV_OPA_COVER` |

---

## 3. `VIEW_LIVE` レイアウト（466×466 真円セーフエリア）

- **映像レイヤー**: `lv_image` (`466×466`, `LV_COLOR_FORMAT_RGB565`, 1:1 中央正方形クロップ済み)。
- **レチクルレイヤー（固定プール 16 個、`DESIGN_SYSTEM.md` 枠線禁止の撮影 HUD 例外）**:
  - `bg_opa = LV_OPA_TRANSP`, `border_width = 2`, `radius = 4`, `shadow_width = 0`, クリック透過。
  - 合焦（`FOCUSED`）: `#22C55E` / ターゲット（`TARGET`）: `#F59E0B` / トラッキング（`TRACKING`）: `#38BDF8` / 通常検出（`NORMAL`）: `#E4E4E7` (`LV_OPA_70`)。
- **上部・下部グラデーション補助幕**（クリック透過、`static lv_grad_dsc_t`）:
  - 上部: `y = 0..108`, `466×108 px`, `#000000 LV_OPA_50` → `LV_OPA_TRANSP`
  - 下部: `y = 350..466`, `466×116 px`, `LV_OPA_TRANSP` → `#000000 LV_OPA_60`
- **黒縁取りテキスト（`OutlinedLabel`）**:
  - **AlphaView 全画面の最小フォントサイズを `20px` 以上（`montserrat_20` / `22`、アイコン `orb_font_icons_22`）** とし、単一 `lv_label`（`pad_all = 1`）＋ `LV_EVENT_DRAW_MAIN_BEGIN` での 4 方向斜めオフセット（`±1px`, `#000000`）描画により、内部 SRAM を圧迫せず白飛び〜暗所の動的背景でも高コントラストを確保する（既存フォント再利用で Flash 増ゼロ）。
- **上部 HUD（`y = 26` 開始、20px 以上）**:
  - 1 行目（`montserrat_20` + `orb_font_icons_22`）: カメラバッテリー（`ORB_ICON_BATTERY` + `47%`、`<=20%` アンバー `#FACC15` / `<=10%` コーラルレッド `#F87171`）+ 残り撮影可能枚数（`6317`、`0` 時 `#F87171`）
  - 2 行目（`montserrat_20` + `orb_font_icons_22`）: 静止画カメラアイコン（`ORB_ICON_CAMERA`）＋露出モード（`M` / `A` / `S` / `P`） + フォーカスモード（`AF-C` 等、`MF` 時 `#FACC15`） + フォーカスエリア短縮（`WIDE` / `ZONE` / `CTR` / `SPT-S/M/L` / `TRK`）
- **下部 HUD（下端 `y = 432`、ドック表示中は自動非表示、20px 以上）**:
  - 1 行目（`montserrat_20` + `orb_font_icons_22`, `#FFFFFF`）: シャッタースピード（`1/60`） + F 値（`F5.6`） + 露出補正（`0.0` 時は `±0.0`、非ゼロ時は `+0.3`/`-0.7` アンバー `#FACC15`） + ISO 感度（`ISO 6400` / `ISO AUTO`）
  - 2 行目（`montserrat_20`, `#E4E4E7`）: ホワイトバランス短縮（`AWB` / `DAY` / `CLD` / `SHD` / `TUNG` / `FLSH` / `C.TMP`） + DRO 設定（`0xD201`: `DRO AUTO` / `DRO OFF` / `DRO Lv1..5` / `HDR AUTO` 等）
- **タップ時オーバーレイドック**（2 段大型配置、画面中央タップで表示、6 秒無操作または再タップで非表示、各ボタン `54×54 px`）:
  - 上段（3 ボタン、`gap = 24 px`）：
    1. OSD 表示切替（`ORB_ICON_SUN` / Sky Blue アクティブ、AF/顔枠も一括包含。OFF 時は枠も非表示、ON 時は Settings 内の `Frames` 設定に従う）
    2. Overlay 一時 ON/OFF トグル（`"OVL"` / Sky Blue アクティブ。純粋な ON/OFF 専用で画面遷移しない。参照未設定時に押すと `"Set OVL Image\nin Settings"` トーストを 2.2 秒表示）
    3. AlphaView 撮影画像ギャラリー（`ORB_ICON_IMAGE_PLUS` → 内部画面 `VIEW_GALLERY` 再生モード、ランチャーには追加しない）
  - 下段（2 ボタン、**`gap = 64 px` の広間隔**で誤タップ防止）：
    4. 接続・設定（`ORB_ICON_SETTINGS` → `VIEW_SETTINGS`）
    5. ホーム復帰（`ORB_ICON_HOME`、ローズ危険色 → `CloseSession` + `wifiStaDisconnect` + `notifyCoreClosed()`）
- **シャッター演出 & 撮影直後プレビュー & 自動保存**:
  - 基板 `PWR` ボタン（`Key2` → `GPIO3` `SYS_OUT`）の短押し（`30〜800 ms` で離した時点）でシャッター実行。長押し（`>= 800 ms`）は電源オフ誤爆防止のため無視。
  - 実行時に白半透明フラッシュ（120ms）を表示し、リサイズ済み撮影直後画像（`0xFFFFC003`、`isDecodableJpeg()` 検証済み。未取得時は直前 LiveView JPEG をフォールバック）を `/littlefs/alphaview/` へ自動保存するとともに、上部に `"REVIEW"` ピル（`y = 92`, `montserrat_20`）付きで 2 秒表示（画面タップで即ライブビュー復帰）。
  - 接続中にカメラ本体側のシャッターで撮影した場合も、`0xD215` (`ObjectInMemory`) 変化または `0xD249` (`RemainingShots`) 減少を検知して自動的に `/littlefs/alphaview/` へ取り込み、白フラッシュで通知する。

---

## 4. `VIEW_GALLERY` レイアウト（AlphaView 専用 `/littlefs/alphaview/`）

- `Photo` アプリ（`/littlefs/photos/`）とは完全に独立し、AlphaView で撮影した画像のみを新しい順に表示する。
- **2 つのモードを分離**:
  - **再生モード（`Gallery` ボタンから）**: 上部 `1 / N` ＋ 下部 `[ Back ]` / `[ Delete ]`（ゴミ箱・確認モーダル付き）。OVL の `Use` ボタンは非表示で完全独立。
  - **参照選択モード（Settings `OVL IMAGE → Select` から）**: 上部 `OVL 1 / N` ＋ **ゴミ箱は非表示** ＋ 画面中央タップまたは下部 `[ Use ]` ボタンで即オーバーレイ画像に設定し、`VIEW_LIVE` へ自動復帰（オーバーレイ ON）。
- **左右移動（両モード共通）**: **左右スワイプ（`dx >= 45px`）** および左右端 `<` / `>` 真円ボタン（2 枚以上時）の両対応。
- **高速参照セット**: 表示中の PSRAM 466×466 RGB565 バッファを直接 `setReferenceRgb565()` へ渡すことで、JPEG 再デコードなしに即座に参照画像＋Sobel エッジマップを生成する。
