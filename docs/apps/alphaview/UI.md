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
- **実機文字セット**: ASCII（英語）統一（`orb_ui_theme.hpp` の Montserrat 4 段階＋Lucide アイコンフォント再利用）。

---

## 2. ビュー構成（`showView(ViewId)` 単一排他）

| ViewId | 役割 | 背景 |
| :--- | :--- | :--- |
| `VIEW_CONNECT` | 接続待機・SSDP 探索・ペアリング待機（`"Press OK on camera"`）・エラー復帰 | `#000000` `LV_OPA_COVER` |
| `VIEW_LIVE` | 466×466 1:1 魚眼ライブビュー＋16 枠レチクルプール＋上下 OSD＋タップ時下部ドック | `#000000` `LV_OPA_COVER` |
| `VIEW_SETTINGS` | カメラ IP・SSDP 再探索・Wi-Fi 選択・OSD/枠トグル・LV 画質・カメラ詳細 | `#000000` `LV_OPA_COVER` |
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
  - 上部: `y = 0..96`, `466×96 px`, `#000000 LV_OPA_50` → `LV_OPA_TRANSP`
  - 下部: `y = 362..466`, `466×104 px`, `LV_OPA_TRANSP` → `#000000 LV_OPA_60`
- **黒縁取りテキスト（`OutlinedLabel`）**:
  - すべてのライブビュー OSD 文字を **`16px` 以上** とし、単一 `lv_label`（`pad_all = 1`）＋ `LV_EVENT_DRAW_MAIN_BEGIN` での 4 方向斜めオフセット（`±1px`, `#000000`）描画により、内部 SRAM を圧迫せず白飛び〜暗所の動的背景でも高コントラストを確保する（既存フォント再利用で Flash 増ゼロ）。
- **上部 HUD（α9 III 準拠：システム・カメラ状態、`y = 28` 開始）**:
  - 1 行目（`montserrat_16` + `orb_font_icons_16`）: 露出モード角丸バッジ（`[M]` / `[A]` / `[S]` / `[P]`, `#0EA5E9`） + カメラバッテリー（`ORB_ICON_BATTERY` + `47%`、`<=20%` アンバー `#FACC15` / `<=10%` コーラルレッド `#F87171`）+ 残り撮影可能枚数（`6317`、`0` 時 `#F87171`）
  - 2 行目（`montserrat_16` + `orb_font_icons_16`, `#E4E4E7`）: ドライブモード専用アイコン（単写 `ORB_ICON_DRV_SINGLE` / 連写 `ORB_ICON_DRV_CONT`＋速度 `Hi+`/`Hi`/`M`/`L` / タイマー `ORB_ICON_DRV_TIMER`＋秒数 / ブラケット `ORB_ICON_DRV_BRK`、高速連写時は `#38BDF8` 強調） + ホワイトバランス短縮（`AWB` / `DAY` / `CLD` / `SHD` / `TUNG` / `FLSH` / `C.TMP`） + フォーカスエリア短縮（`WIDE` / `ZONE` / `CTR` / `SPT-S/M/L` / `TRK`）
- **下部 HUD（α9 III 準拠：露出・フォーカス、下端 `y = 430`、ドック表示中は自動非表示）**:
  - 1 行目（`montserrat_20`, `#FFFFFF`）: シャッタースピード（`1/60`） + F 値（`F5.6`） + 露出補正（`+0.0`、非ゼロ時はアンバー `#FACC15`）
  - 2 行目（`montserrat_18`, `#FFFFFF`）: AF 合焦インジケータ（`12×12` 円：合焦=緑 `#22C55E` 塗りつぶし＋黒縁 / 追従=青 `#38BDF8` 塗りつぶし＋黒縁 / 未合焦=灰 `#A1A1AA` 中抜きリングで CUD 対応） + フォーカスモード（`AF-C` 等、`MF` 時 `#FACC15`） + ISO 感度（`ISO 6400` / `ISO AUTO`）
- **タップ時オーバーレイドック**（`y = 398` 中心、画面中央タップで表示、6 秒無操作または再タップで非表示）:
  - 4 つの真円アイコンボタン（`46×46 px`, `gap = 14 px`, 合計幅 `226 px`）：
    1. OSD 表示切替（`ORB_ICON_SUN` / Sky Blue アクティブ）
    2. AF/顔枠表示切替（`ORB_ICON_COMPASS` / Sky Blue アクティブ）
    3. 接続・設定（`ORB_ICON_SETTINGS` → `VIEW_SETTINGS`）
    4. ホーム復帰（`ORB_ICON_HOME` → `CloseSession` + `wifiStaDisconnect` + `notifyCoreClosed()`）
- **シャッター演出 & 撮影直後プレビュー**:
  - 基板 `PWR` ボタン（`Key2` → `GPIO3` `SYS_OUT`）の短押し（`30〜800 ms` で離した時点）でシャッター実行。長押し（`>= 800 ms`）は電源オフ誤爆防止のため無視。
  - 実行時に白半透明フラッシュ（120ms）を表示し、撮影直後画像（`0xFFFFC001` / `0xFFFFC003`）取得時は上部に `"REVIEW"` ピル（`y = 92`, `montserrat_16`）付きで 2 秒表示（画面タップで即ライブビュー復帰）。
