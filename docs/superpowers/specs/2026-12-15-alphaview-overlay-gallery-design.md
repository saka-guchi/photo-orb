# AlphaView 画角合わせオーバーレイ & 撮影画像ギャラリー 設計書

日付: 2026-12-15  
対象コンポーネント: `examples/esp-idf/03_esp-brookesia/components/brookesia_app_alphaview/`  
関連ドキュメント: [docs/apps/alphaview/DESIGN.md](../../apps/alphaview/DESIGN.md), [docs/apps/alphaview/UI.md](../../apps/alphaview/UI.md), [docs/system/DESIGN_SYSTEM.md](../../system/DESIGN_SYSTEM.md)

---

## 1. 背景と目的（Intent & Why）

- **目的**: Sony α9III のライブビュー映像（466×466 真円 1:1 魚眼クロップ）に対し、指定した参照画像を半透過またはエッジ強調で重畳し、**定点撮影・リフォトグラフィ・連続カットの画角合わせ**を円形サブモニター上で完結できるようにする。
- **撮影画像の独立管理**: PWR ボタン短押しで撮影した画像をデバイス（LittleFS）の専用領域（`/littlefs/alphaview/`）へ自動保存し、既存の `Photo` アプリ（`/littlefs/photos/`）とは**完全に独立**させて閲覧・参照画像設定・削除を行えるようにする。

---

## 2. ゴール・非ゴール・アンチゴール

### ゴール（v1 で実現すること）
1. **2 つの重畳モードと Settings からの調整・切替**:
   - **Ghost（オニオンスキン）**: 参照画像をライブビューへ半透過合成。不透明度を Settings から **25% / 50% / 75%**（デフォルト 50%）で切替可能。
   - **Edge（エッジ抽出オーバーレイ）**: 参照画像から Sobel 3×3 輝度勾配で輪郭を抽出し、ライブビュー上へ強調重畳。Settings から **閾値（Low / Mid / High）** および **エッジ色（Yellow / Red / Cyan / White）**（デフォルト Mid / Yellow `#FACC15`）を切替可能。
2. **ライブビュー上からのワンタップ操作（1 列 5 ボタン下部ドック）**:
   - `Frames`（AF/顔/トラッキング枠）は `OSD` に包含し（`OSD` OFF 時は枠も非表示、`OSD` ON かつ `Settings` 内の `Frames` ON 時のみ枠表示）、下部ドックから `Frames` 単独ボタンを外す。
   - 下部ドックを 1 列 5 ボタン **`[ OSD ] [ OVL ] [ Gallery ] [ Settings ] [ Home ]`** とし、`AlphaView` 内部ビューとして完結させる（ランチャーへのアプリ追加なし）。
3. **PWR 撮影画像の自動保存（独立ストレージ）**:
   - PWR ボタン短押し撮影時、取得した PostView JPEG（カメラ設定で PostView が得られない場合は直前の LiveView JPEG）を LittleFS の **`/littlefs/alphaview/`** へ自動保存する（`Photo` アプリの `/littlefs/photos/` とは完全独立）。
4. **AlphaView 専用再生画面（`VIEW_GALLERY`）**:
   - 下部ドックから直接開ける再生画面で、`/littlefs/alphaview/` 内の画像のみを新しい順に表示する（`Photo` アプリの `/littlefs/photos/` は参照しない）。
   - 該当画像を表示した状態で **画面中央タップ** すると参照画像に設定され、Overlay ON の状態でライブビューへ戻る。
   - 表示中の画像の **削除機能**（誤操作防止の確認ダイアログ付き。参照中の画像を削除した場合は参照状態を解除）。
5. **設定画面（`VIEW_SETTINGS`）との連携**:
   - 設定画面に Overlay セクション（`Ghost` / `Edge` モード切替、Ghost 不透明度 `25% / 50% / 75%`、Edge 閾値 `Low / Mid / High`、Edge 色 `Yel / Red / Cyn / Wht`、Gallery 起動、参照クリア）を配置し、各設定は NVS `"alphaview"` に永続化する。

### 非ゴール（v1 スコープ外・将来拡張）
- ブリンク比較モード・差分モード・参照画像のピンチ拡大/回転。
- `AlphaView` 撮影画像の `Photo` アプリ側スライドショー表示（正方形前提の `Photo` アプリとは意図的に独立）。

### アンチゴール
- LVGL のソフトウェア全面アルファ合成によるライブビュー FPS の大幅低下。
- 内部 SRAM 圧迫による CO5300 縞状残像や Wi-Fi 切断の誘発。
- `Photo` アプリの `/littlefs/photos/` 領域への非正方形 JPEG 混入やメタデータ破損。

---

## 3. 採用アプローチとトレードオフ（Approaches）

| 案 | 方式 | トレードオフ | 採否 |
| :--- | :--- | :--- | :--- |
| **案 A（採用）** | **Core 1（`LiveViewDecoder`）での直接ピクセル合成** | 参照画像設定時に 1 回だけ PSRAM へ `466×466 RGB565`（約 424 KB）と `466×466 8-bit Sobel エッジマップ`（約 217 KB）を生成し、毎フレームのリサイズループ内で直接合成する。LVGL 負荷・内部 SRAM 増ゼロで FPS を維持でき、将来の不透明度・閾値・色変更もエッジ再計算なしで対応可能。 | **採用** |
| 案 B | LVGL の別 `lv_image` を上から半透過重ね描画 | 実装は単純だが、466×466 全面のソフトアルファ合成が毎フレーム走り FPS が大きく低下する。 | 不採用 |

---

## 4. アーキテクチャ・データ設計

### 4.1 ストレージ分離（`storage/alphaview_gallery.hpp / .cpp`）
- **LittleFS マウント**: `esp_littlefs_mounted("storage")` でマウント済みかを確認し、未マウント時のみ `/littlefs`（パーティション `"storage"`）をマウントする（`PhotoStore` と競合しない）。
- **ディレクトリ分離（AlphaView 専用）**:
  - 保存・閲覧・削除対象は `/littlefs/alphaview/` のみ（ファイル名: `av_XXXXXXXX.jpg`、連番、最大 200 枚、空き容量 512 KB 未満時は最古ファイルを自動削除してから保存）。
  - `Photo` アプリの `/littlefs/photos/` には一切アクセスしない。
- **一覧取得**: `/littlefs/alphaview/` 内の `.jpg` を新しい順（降順）で返却する。

### 4.2 参照画像プリプロセス & Core 1 合成（`LiveViewDecoder` 拡張）
- **PSRAM バッファ（参照画像設定時のみ確保、アプリ終了時解放）**:
  - `_ref_rgb565`: `466 × 466 × 2 B = 434,312 B`（16B アライン PSRAM）
  - `_ref_edge`: `466 × 466 × 1 B = 217,156 B`（16B アライン PSRAM、各画素の Sobel 勾配強度 `0..255`）
- **参照画像読み込み（`setReferenceJpeg`）**:
  - `/littlefs/alphaview/` の任意 W×H Baseline JPEG を `esp_new_jpeg` でデコードし、中央最大正方形を 466×466 RGB565 へ切り出し・スケーリングして `_ref_rgb565` へ格納する（ライブビューの 1:1 センタークロップと幾何学的に完全一致させる）。
  - `_ref_rgb565` から輝度（`Y ≈ (R*77 + G*150 + B*29) >> 8`）を算出し、3×3 Sobel カーネル（`|Gx| + |Gy|` を 0..255 へクランプ）で `_ref_edge` を生成する。
- **毎フレーム合成（`decodeAndCropTo466` のリサイズループ内）**:
  - `OverlayMode::OFF` または参照未設定: 従来通りコピーのみ。
  - `OverlayMode::GHOST`（不透明度 `25% / 50% / 75%`）:
    - 50%: `((live & 0xF7DE) >> 1) + ((ref & 0xF7DE) >> 1)`
    - 25% / 75%: 上記 50% 結果と `live` または `ref` をさらに 50% ブレンド（乗算なし・シフトと加算のみで高速処理）
  - `OverlayMode::EDGE`（閾値 `Low=55 / Mid=90 / High=140`、色 `Yellow #FACC15 / Red #EF4444 / Cyan #38BDF8 / White #FFFFFF`）:
    - `_ref_edge[idx] >= threshold` の画素を選択色の RGB565 値で上書き（それ以外はライブ画素そのまま）。8-bit 強度マップ保持により、閾値・色変更時は再デコード不要で即反映。
- **スレッド安全性**: 参照バッファの更新・クリア・参照は専用ミューテックス（`_ref_mux`）で保護し、デコードループ 1 フレーム単位で安全にロックする。

### 4.3 PWR 撮影時の自動保存（`AlphaViewController`）
- `ptpTaskLoop()` 内で PWR 短押しシャッター実行後：
  - PostView JPEG 取得成功時 → その JPEG を `/littlefs/alphaview/` へ保存。
  - PostView タイムアウト / 取得不可時 → 直前に受信した LiveView JPEG（`_mb_jpeg` 相当の最新キャッシュ）を `/littlefs/alphaview/` へフォールバック保存。
- 保存完了時は `UiSnapshot` に直近保存完了通知（カウンタ等）を載せ、必要なら画面上部に短いフィードバックを表示する。

---

## 5. UI 仕様（466×466 円形デザインシステム v2 準拠）

### 5.1 ライブビュー 下部ドック（`VIEW_LIVE`、1 列 5 ボタン）
画面中央タップで表示（6 秒無操作または再タップで非表示）。ドック表示中は下部 HUD を非表示にする。

```text
   [ OSD ]   [ OVL ]   [ Gallery ]   [ Settings ]   [ Home ]     ← y = 386（1 列 5 ボタン, 46×46, gap = 12, 幅 278px）
```

1. **`OSD`**（`46×46` 円形、`ORB_ICON_SUN`）: 撮影情報 HUD および AF/顔/トラッキング枠の一括 ON/OFF（OFF 時は枠も非表示。ON 時は `Settings` 内の `Frames` 設定に従って枠を表示）。
2. **`OVL`**（`46×46` 円形、ラベル `"OVL"`）: オーバーレイ一時 ON/OFF トグル（ON = `#0EA5E9`、OFF = `#18181B`）。参照画像が未設定の状態で押された場合は自動で `VIEW_GALLERY` を開く。
3. **`Gallery`**（`46×46` 円形、`ORB_ICON_IMAGE_PLUS`）: `AlphaView` 内部の再生画面 `VIEW_GALLERY` を開く（ランチャーには追加しない）。
4. **`Settings`**（`46×46` 円形、`ORB_ICON_SETTINGS`）: `VIEW_SETTINGS` を開く（`Ghost` / `Edge` モード切替、および `Frames` 個別 ON/OFF はこの中に配置）。
5. **`Home`**（`46×46` 円形、`ORB_ICON_HOME`）: 終了してランチャーへ戻る。

### 5.2 再生・参照画像選択画面（`VIEW_GALLERY`、AlphaView 専用）
- **背景**: `466×466` 純黒（`#000000 LV_OPA_COVER`）、全画面写真プレビュー（`lv_image` 466×466、PSRAM プレビューバッファへデコード表示）。
- **上部ヘッダ（`y = 32`）**:
  - 枚数インジケータ（例: `1 / 8`、0 枚時は中央に `"No captured photos"` 表示）。参照中の写真には小さな `"REF"` バッジを表示。
- **中央タップ操作**:
  - 写真が表示されている状態で画面中央をタップ → **表示中の写真を参照画像に設定** → `Overlay ON` にして `VIEW_LIVE` へ自動遷移（未接続時は `VIEW_CONNECT` へ戻る）。
  - ヒントラベル（`"Tap photo to set overlay"`、`y = 342`、控えめな白＋黒縁または半透明ピル）。
- **左右送り操作**:
  - 左右端（`x = 34`, `x = 432`, `y = 233`）に `46×46` 半透明丸ボタン（`<` / `>`）を配置し、前後の写真へ切替（1 枚以下のときは非表示）。
- **下部アクションバー（`y = 396`）**:
  - `[ Back ]`（`ORB_ICON_ARROW_LEFT`, `46×46`）
  - `[ Clear ]`（参照解除、参照設定中のみ有効）
  - `[ Delete ]`（`ORB_ICON_TRASH_2`, `46×46`, ローズ危険色 `#360E15` / `#FDA4AF`）→ タップ時に確認モーダル（`"Delete photo?"` + `[ X ]` / `[ Check ]` `48×48`）を表示し、確定で `/littlefs/alphaview/` から削除。

### 5.3 NVS 永続化（名前空間 `"alphaview"`）
- `ovl_mode`（`uint8_t`: `0=Ghost`, `1=Edge`、デフォルト `0=Ghost`）
- `ovl_opa`（`uint8_t`: `0=25%`, `1=50%`, `2=75%`、デフォルト `1=50%`）
- `ovl_eth`（`uint8_t`: `0=Low(55)`, `1=Mid(90)`, `2=High(140)`、デフォルト `1=Mid`）
- `ovl_ecol`（`uint8_t`: `0=Yellow`, `1=Red`, `2=Cyan`, `3=White`、デフォルト `0=Yellow`）
- 参照画像パスはセッション内保持（アプリ再起動時は未選択 OFF から開始し、起動直後の不要なデコード負荷を避ける）。

---

## 6. 変更対象ファイル一覧（予定）

- `components/brookesia_app_alphaview/CMakeLists.txt`（`joltwallet__littlefs` 依存追加、新規ソース登録）
- `components/brookesia_app_alphaview/storage/alphaview_gallery.hpp / .cpp`（新規: 独立フォルダ管理・一覧・保存・削除）
- `components/brookesia_app_alphaview/pipeline/liveview_decoder.hpp / .cpp`（参照画像読み込み・Sobel エッジ生成・Core 1 合成・プレビューデコード）
- `components/brookesia_app_alphaview/pipeline/alphaview_controller.hpp / .cpp`（PWR 撮影時自動保存・オーバーレイ制御 API・NVS 永続化）
- `components/brookesia_app_alphaview/ui/alphaview_ui.hpp / .cpp`（2 段ドック、`VIEW_GALLERY`、削除確認モーダル、`VIEW_SETTINGS` 拡張）
- `docs/apps/alphaview/DESIGN.md` / `docs/apps/alphaview/UI.md`（仕様同期）
