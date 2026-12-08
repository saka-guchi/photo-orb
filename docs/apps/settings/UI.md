# Settings アプリ UI 仕様書 (`docs/apps/settings/UI.md`)

本ドキュメントは、端末設定アプリ（`Settings`）の実機（466×466 円形 AMOLED / LVGL）における **UI 仕様正本（v2 統合デザイン準拠）** です。共通カラー・枠線禁止・4 段階フォント・Lucide アイコン・円形セーフゾーン・単一ビュー排他管理は [DESIGN_SYSTEM.md](../../system/DESIGN_SYSTEM.md) に準拠します。

---

## 1. 概要・実装マッピング

| 項目 | 値 / パス |
| :--- | :--- |
| **ランチャー表示名 (`APP_NAME`)** | `"Setting"` |
| **ランチャーアイコン** | `icon_settings_112_112`（ページ `0`） |
| **実装ファイル** | `examples/esp-idf/03_esp-brookesia/components/brookesia_app_settings/` (`esp_brookesia_app_settings.hpp`, `esp_brookesia_app_settings.cpp`) |
| **`App::Config` 種別** | **標準ユーティリティ型**（`status_bar_visual_mode = SHOW_FIXED`, `navigation_bar_visual_mode = HIDE`, `enable_navigation_gesture = 0`） |
| **動的更新タイマー** | `_refresh_timer`（`1000 ms` 周期で一覧タイルおよび詳細モーダルの時刻・バッテリー・Wi-Fi・ストレージ表示を更新） |

> **移行メモ:** 実機コードは、旧「縦積み即時反映カード」から本仕様（2 列拡張ブロックグリッド ＋ `draft` 個別調整モーダル）へ順次移行する。

---

## 2. 単一ビュー排他管理 (`show_view(ViewId)`)

一覧画面および各モーダルは独立したルートコンテナとして生成し、単一遷移関数 `show_view(ViewId)` により非表示ビューへ必ず `LV_OBJ_FLAG_HIDDEN` を付与して切り替える。

| ViewId | 種別 | 操作ボタン構成 |
| :--- | :--- | :--- |
| **`VIEW_LIST`** | 2 列拡張タイルグリッド一覧 | 下部固定暗幕上に真円 `arrow-left`（`46×46 px`）→ `notifyCoreClosed()` |
| **`VIEW_MODAL_BRIGHTNESS`** | 編集モーダル（`draft` 保持） | 下部 `x`（破棄） / `check`（確定）各 `48×48 px` |
| **`VIEW_MODAL_CLOCK`** | 編集モーダル（`draft` 保持） | 下部 `x`（破棄） / `check`（確定）各 `48×48 px` |
| **`VIEW_MODAL_SLEEP`** | 編集モーダル（`draft` 保持） | 下部 `x`（破棄） / `check`（確定）各 `48×48 px` |
| **`VIEW_MODAL_BATTERY`** | 閲覧専用詳細モーダル | 下部中央 `arrow-left`（`46×46 px`）→ `VIEW_LIST` |
| **`VIEW_MODAL_WIFI`** | Wi-Fi STA スキャン・接続・消去モーダル | 縦スクロール + 下部中央 `arrow-left`（`46×46 px`）→ `VIEW_LIST` |
| **`VIEW_MODAL_WIFI_PASS`** | Wi-Fi パスワード入力モーダル（無枠 `textarea` + 暗色キーボード） | 下部 `x`（取消） / `check`（接続・NVS 保存）各 `48×48 px` |
| **`VIEW_MODAL_STORAGE`** | 閲覧専用詳細モーダル（About 併載） | 下部中央 `arrow-left`（`46×46 px`）→ `VIEW_LIST` |

---

## 3. 一覧画面仕様（`VIEW_LIST`: 拡張ブロック 2 列グリッド・案 B ベース）

```text
          ╭─────────────────────────────╮  y = 0
          │     [StatusBar 64 px]       │  y = 24px(文字上端): Wi-Fi / Clock / Batt
          ├─────────────────────────────┤  y = 64 (VisualArea y1)
          │   ┌──────────┐ ┌──────────┐ │  width = 304 px, 2列 (145 x 104 px)
          │   │ [sun]    │ │ [clock]  │ │  gap = 14 px, radius = 22 px
          │   │   100%   │ │  12:30   │ │  bg = #18181B, border = 0
          │   │Brightness│ │  Clock   │ │
          │   └──────────┘ └──────────┘ │  pad_top = 8 px, pad_bottom = 86 px
          │   ┌──────────┐ ┌──────────┐ │  (LV_SCROLL_DIR_VER)
          │   │ [moon]   │ │[battery] │ │
          │   │    3m    │ │   85%    │ │
          │   │  Sleep   │ │ Battery  │ │
          │   └──────────┘ └──────────┘ │
          │   ┌──────────┐ ┌──────────┐ │
          │   │ [wifi]   │ │[hard-drv]│ │
          │   │  Idle    │ │ 21.4 MB  │ │
          │   │  Wi-Fi   │ │ Storage  │ │
          │   └──────────┘ └──────────┘ │
          │ ░░░░░░░░░ ( <- ) ░░░░░░░░░░ │  下部暗幕グラデーション + 46x46 arrow-left
          ╰─────────────────────────────╯  y = 466
```

### 3.1 レイアウト＆寸法

- **上部ステータス**: `orb_sys` の `StatusBar`（`SHOW_FIXED` 高さ `64 px`、テキスト上端 `y ≈ 24 px`）で Wi-Fi・時刻・バッテリーを上部中央 1 クラスタ表示。
- **縦スクロールコンテナ (`panel`)**: `LV_SCROLL_DIR_VER`、幅 **`304 px`**、高さ `va_h`（StatusBar 下端から画面下端まで）、水平中央配置。
  - パディング: `pad_top = 8 px`、**`pad_bottom = 86 px`**（最下部タイルが円弧ベゼルや下部戻りボタンに隠れない余裕を確保）。
  - レイアウト: 2 列グリッド（`gap = 14 px`、`pad_column = 14 px`、`pad_row = 14 px`）。
- **タイル規格**: サイズ **`145 × 104 px`**（2 列合計 `145×2 + 14 = 304 px`）、`bg = #18181B`（押下時 `#27272A`）、`radius = 22 px`、**`border_width = 0`**, `shadow_width = 0`。
- **固定下部戻り操作**: 画面下端に暗幕グラデーション領域（`#000000` 透過 `0% -> 100%`, `LV_GRAD_DIR_VER`, 非スクロール前景）を設け、中央に共通真円戻りボタン（`46 × 46 px`, `#27272A`, `arrow-left` アイコンのみ）を固定配置する。押下で `notifyCoreClosed()`。

### 3.2 標準搭載 6 ブロック

| # | ブロック名（ASCII） | Lucide アイコン | 主表示 (`Title`) | 補助表示 (`Meta`) | タップ遷移先 |
| :-: | :--- | :--- | :--- | :--- | :--- |
| 1 | `Brightness` | `sun` | `"%d%%"`（例: `"100%"`） | `"Brightness"` | `VIEW_MODAL_BRIGHTNESS` |
| 2 | `Clock` | `clock` | `"%02d:%02d"`（12h 時も簡潔表記） | `"Clock · 24h"` / `"Clock · 12h"` | `VIEW_MODAL_CLOCK` |
| 3 | `Sleep` | `moon` | `"Off"` / `"1m"` / `"3m"` / `"10m"` | `"Sleep"` | `VIEW_MODAL_SLEEP` |
| 4 | `Battery` | `battery` | `"%d%%"` / `"N/A"` | `"Charging"` / `"Low dim"` / `"Discharging"` | `VIEW_MODAL_BATTERY` |
| 5 | `Wi-Fi` | `wifi` | `"Idle"` / `"AP On"` | `"Wi-Fi"` | `VIEW_MODAL_WIFI` |
| 6 | `Storage` | `hard-drive` | `"%u.%u MB"` / `"Unmounted"` | `"%u photos"` / `"Storage"` | `VIEW_MODAL_STORAGE` |

> **言語ブロック除外について:** `DESIGN_SYSTEM.md` §5.2 の Flash 容量見積りに基づき、v1 では実機 UI を **ASCII（英語）限定** とするため、「Language（日本語/English）」タイルは搭載しない。

---

## 4. 個別調整モーダル & 詳細モーダル仕様

### 4.1 編集系モーダル共通ルール（`draft` 保持 ＋ 2 ボタン確定）

`Brightness` / `Clock` / `Sleep` の調整モーダルでは、以下のルールを厳守する。

1. **一時変数 (`draft`) 管理**: モーダルを開いた時点で現在値を `draft` にコピーし、編集中は `draft` のみを書き換える（`check` 押下まで NVS 永続化・確定を行わない）。
   - ※ `Brightness` のみ視認確認のため編集中はバックライトへ一時プレビュー反映してよいが、**`x`（キャンセル）押下時は必ず元の輝度へ復元**する。
2. **大型数値表示**: 調整中の主要数値は `Hero`（`44〜68 px`, `#FFFFFF`）で中央表示する。
3. **最下部 2 ボタン固定配置**（各真円 **`48 × 48 px`**, `gap = 24 px`, `radius = LV_RADIUS_CIRCLE`, `border_width = 0`）:
   - **左（キャンセル）**: `x` アイコンのみ（`#27272A`）→ `draft` を破棄し `show_view(VIEW_LIST)`。
   - **右（設定反映）**: `check` アイコンのみ（`#0EA5E9`）→ 設定を確定・永続化し `show_view(VIEW_LIST)`。

### 4.2 各編集モーダル詳細

| モーダル | 表示・調整 UI | 確定時処理 (`check`) |
| :--- | :--- | :--- |
| **`VIEW_MODAL_BRIGHTNESS`** | 中央 `Hero`: `"%d%%"` + スライダー（`10〜100`, 10% 刻み, トラック `#27272A`, インジケーター `#0EA5E9`, ノブ `#FFFFFF`） | `orb_sys::setBrightness(draft_bright)`（NVS `sys_cfg/bright` 保存） |
| **`VIEW_MODAL_CLOCK`** | 中央 `Hero`: 時刻表示（`HH:MM`）+ `24-Hour` カプセル切替ピル（`#0EA5E9` / `#27272A`, `h=44`）+ `4` 個の調整ボタン（`-1h`, `+1h`, `-1m`, `+1m`, `h=46`, `#27272A`, `gap=12`） | `orb_sys::setClock24h(draft_24h)`（NVS `sys_cfg/clk24h` 保存 + StatusBar 更新）＆ `settimeofday()` で時刻差分を適用 |
| **`VIEW_MODAL_SLEEP`** | 中央 `Title`: `"Screen Sleep"` + 4 択カプセルピル（`Off (0)`, `1m (60)`, `3m (180)`, `10m (600)`, 高さ `46 px`, `gap=14`, 選択中 `#0EA5E9` / 未選択 `#27272A`） | `orb_sys::setScreenSleepSec(draft_sleep)`（NVS `sys_cfg/sleep_s` 保存） |

### 4.3 閲覧専用詳細モーダル（`Battery` / `Wi-Fi` / `Storage`）

- 無枠サーフェスカード（`#18181B`, `radius = 22 px`, `border_width = 0`, 幅 `304 px`）に詳細情報を表示し、最下部中央の真円 **`46 × 46 px`**（`#27272A`, `arrow-left` アイコンのみ）で `VIEW_LIST` へ戻る。

| モーダル | 表示内容 |
| :--- | :--- |
| **`VIEW_MODAL_BATTERY`** | 残量（`Hero` `"%d%%"`）＋ 電圧・状態（`Spec` `"%umV \| %s"`、低残量減光時は `"(Low dim)"` を `#38BDF8` 表示、未接続/PMU 不可時は `"PMU unavailable"` 等） |
| **`VIEW_MODAL_WIFI`** | 現在の接続/保存 SSID・IP 表示、`スキャン / Scan`（2.4GHz 周辺 SSID 検索）・`消去 / Forget` ボタン、検出 SSID リスト（タップでオープン AP は即接続、暗号化 AP は `VIEW_MODAL_WIFI_PASS` へ遷移） |
| **`VIEW_MODAL_STORAGE`** | マウント状態に応じて `"LittleFS: Open Photo to mount"` または `"Photos: %u \| Used: %u.%u / %u.%u MB"`（`Spec`）＋ ファームウェア情報 `"Orb v1.0 \| IDF %s"`（`Meta` `#A1A1AA`） |

---

## 5. ライフサイクルと解放ルール

| イベント | 振る舞い |
| :--- | :--- |
| **`run()`** | `VIEW_LIST` および各モーダルのルートコンテナを構築し、`show_view(VIEW_LIST)` を実行後、`_refresh_timer`（`1000 ms`）を生成する |
| **`back()`** | モーダル表示中なら `show_view(VIEW_LIST)` で一覧へ戻し、`VIEW_LIST` 表示中なら `notifyCoreClosed()` でランチャーへ戻る |
| **`close()` / `cleanResource()`** | `_refresh_timer` が存在すれば `lv_timer_del()` して `nullptr` 化し、すべてのメンバウィジェットポインタを `nullptr` リセットする |

---

## 6. 将来のマルチアプリ対応に向けた拡張メモ

- 現在 `StorageStats` に `photo_count` という写真アプリ寄りの項目が残っている。将来猫アプリ等も LittleFS を共有する段階では、汎用ストレージ統計（例: `Used / Total MB` 共通表示＋アプリ別内訳）へ整理すること。
- Settings に新項目を追加する場合は、必ず `VIEW_LIST` の 2 列グリッド（幅 `304 px`, タイル `145×104 px`, `gap = 14 px`）に追加し、編集可能項目であれば `draft` 保持＋`x` / `check` の 2 ボタン調整モーダルを新設すること。
