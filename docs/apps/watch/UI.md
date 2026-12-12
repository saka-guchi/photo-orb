# Watch アプリ UI 仕様書 (`docs/apps/watch/UI.md`)

本ドキュメントは、アンティーク懐中時計アプリ **`Watch`**（OMEGA Chronotachymètre / Cal.19'''）のオンデバイス LVGL 9 UI 仕様書です。共通原則は [DESIGN_SYSTEM.md](../../system/DESIGN_SYSTEM.md) に準拠します。

## 1. App::Config モード
- **パターン B（没入フルスクリーン型）**:
  - `status_bar_visual_mode = HIDE`
  - `navigation_bar_visual_mode = HIDE`
  - `flags.enable_navigation_gesture = 0`
  - 描画領域: `466 × 466 px` 真円（中心 `(233, 233)`, `radius = LV_RADIUS_CIRCLE`, `clip_corner = true`）

## 2. ビュー構成（`showView()` 単一排他管理）
1. **表面 (`VIEW_FRONT`)**:
   - 静的文字盤背景 `lv_image`（`watch_dial_front.jpg` → PSRAM RGB565）
   - 動的針レイヤー（`spr_hand_hour`, `spr_hand_minute`, `spr_hand_sub_min`, `spr_hand_chrono_sec`）
2. **裏面 (`VIEW_BACK`)**:
   - 静的ムーブメント背景 `lv_image`（`watch_movement_back.jpg` → PSRAM RGB565）
   - 動的機構レイヤー（`spr_escape_wheel`, `spr_gear_fourth`, `spr_gear_chrono`, `spr_column_wheel`, `spr_chrono_lever`, `spr_balance_wheel`, `spr_hairspring`, `spr_balance_cock`）
3. **オーバーレイ操作バー (`_overlay`)**:
   - タップで表示（5 秒無操作で自動非表示、背景タップで即時非表示）
   - 上部ピル（`y = 26`）: クロノグラフ経過時間 `MM:SS.d` + スワイプヒント（`<- Back` / `Dial ->`）
   - 下部ドック（`y = 408` 中心、下部黒グラデーション背景、`border_width = 0`）:
     - `46 × 46 px` 真円 Lucide ボタン × 3（`gap = 18 px`）: `Play/Pause`（稼働中 `#0EA5E9` / 停止時 `#27272A`）、`Reset`（`ORB_ICON_REFRESH`）、`Home`（`ORB_ICON_HOME` → `notifyCoreClosed()`）

## 3. ジェスチャー＆操作仕様
- **表面で左スワイプ**（`dx <= -60 px`, `|dx| > |dy| * 1.4`）→ 裏面へ即時切替（中間フレーム演出なし）
- **裏面で右スワイプ**（`dx >= +60 px`, `|dx| > |dy| * 1.4`）→ 表面へ即時切替（中間フレーム演出なし）
- **裏面でコラムホイール直接タップ**（`(233, 116)` 半径 `56 px` 以内）→ オーバーレイを出さずにクロノグラフを 1 ステップ進行（`STOPPED_ZERO → RUNNING → PAUSED → STOPPED_ZERO`）＋コラムホイール 1 ノッチ回転＆レバー作動
- **その他の場所タップ** → オーバーレイ表示 / 非表示トグル
