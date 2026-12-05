#include "ui/photo_orb_ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include "esp_log.h"

namespace photo_orb {

namespace {

constexpr const char *TAG = "PhotoOrbUI";
constexpr lv_coord_t SCREEN_SIZE = 466;
constexpr uint32_t OVERLAY_AUTO_HIDE_MS = 8000;

lv_obj_t *makeBtn(lv_obj_t *parent, lv_coord_t w, lv_coord_t h, uint32_t bg_hex, const char *txt,
                  const lv_font_t *font, lv_event_cb_t cb, void *user_data, lv_obj_t **out_lbl = nullptr,
                  uint32_t text_hex = 0xE4E4E7, lv_coord_t radius = 22)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    }
    lv_obj_t *lbl = lv_label_create(b);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_color(lbl, lv_color_hex(text_hex), 0);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_center(lbl);
    if (out_lbl) {
        *out_lbl = lbl;
    }
    return b;
}

} // namespace

PhotoOrbUi::~PhotoOrbUi(void)
{
    destroy();
}

bool PhotoOrbUi::begin(lv_obj_t *screen, ExitCallback on_exit, void *exit_ctx)
{
    _screen = screen;
    _on_exit = on_exit;
    _exit_ctx = exit_ctx;
    _paused = false;

    if (!_decoder.allocBuffers()) {
        ESP_LOGE(TAG, "Failed to allocate PSRAM decoder buffers");
        return false;
    }

    PhotoStore::instance().mount();
    _prefs = PhotoStore::instance().loadPrefs();

    lv_obj_set_size(_screen, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_style_bg_color(_screen, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(_screen, 0, 0);
    lv_obj_set_style_border_width(_screen, 0, 0);
    lv_obj_clear_flag(_screen, LV_OBJ_FLAG_SCROLLABLE);

    // 1. Fullscreen photo image
    _img_obj = lv_image_create(_screen);
    lv_obj_set_size(_img_obj, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(_img_obj, 0, 0);
    lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);

    // 2. Corrupted image fallback box
    _corrupt_box = lv_obj_create(_screen);
    lv_obj_set_size(_corrupt_box, 260, 110);
    lv_obj_center(_corrupt_box);
    lv_obj_set_style_bg_color(_corrupt_box, lv_color_hex(0x121214), 0);
    lv_obj_set_style_bg_opa(_corrupt_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(_corrupt_box, 0, 0);
    lv_obj_set_style_radius(_corrupt_box, 18, 0);
    lv_obj_set_flex_flow(_corrupt_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_corrupt_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(_corrupt_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *c_title = lv_label_create(_corrupt_box);
    lv_label_set_text(c_title, "Corrupted Image");
    lv_obj_set_style_text_color(c_title, lv_color_hex(0xFCA5A5), 0);
    lv_obj_set_style_text_font(c_title, &lv_font_montserrat_18, 0);

    _lbl_corrupt_id = lv_label_create(_corrupt_box);
    lv_label_set_text(_lbl_corrupt_id, "");
    lv_obj_set_style_text_color(_lbl_corrupt_id, lv_color_hex(0x71717A), 0);
    lv_obj_set_style_text_font(_lbl_corrupt_id, &lv_font_montserrat_14, 0);

    // 3. Fullscreen touch gesture capture layer (above image/corrupt box, below overlays)
    _touch_layer = lv_obj_create(_screen);
    lv_obj_set_size(_touch_layer, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(_touch_layer, 0, 0);
    lv_obj_set_style_bg_opa(_touch_layer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(_touch_layer, 0, 0);
    lv_obj_clear_flag(_touch_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_touch_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(_touch_layer, onTouchEvent, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(_touch_layer, onTouchEvent, LV_EVENT_RELEASED, this);

    // 4. Empty (0 photos) screen: full-screen solid black backdrop + centered card
    _empty_box = lv_obj_create(_screen);
    lv_obj_set_size(_empty_box, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(_empty_box, 0, 0);
    lv_obj_set_style_bg_color(_empty_box, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_empty_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(_empty_box, 0, 0);
    lv_obj_set_style_radius(_empty_box, 0, 0);
    lv_obj_set_style_pad_all(_empty_box, 0, 0);
    lv_obj_clear_flag(_empty_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_empty_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_empty_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *empty_panel = lv_obj_create(_empty_box);
    lv_obj_set_size(empty_panel, 290, 260);
    lv_obj_center(empty_panel);
    lv_obj_set_style_bg_opa(empty_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(empty_panel, 0, 0);
    lv_obj_set_style_pad_all(empty_panel, 0, 0);
    lv_obj_set_flex_flow(empty_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(empty_panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(empty_panel, 12, 0);
    lv_obj_clear_flag(empty_panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *e_title = lv_label_create(empty_panel);
    lv_label_set_text(e_title, "PhotoOrb");
    lv_obj_set_style_text_color(e_title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(e_title, &lv_font_montserrat_28, 0);

    lv_obj_t *e_msg = lv_label_create(empty_panel);
    lv_label_set_text(e_msg, "No Photos");
    lv_obj_set_style_text_color(e_msg, lv_color_hex(0xA1A1AA), 0);
    lv_obj_set_style_text_font(e_msg, &lv_font_montserrat_18, 0);

    lv_obj_t *e_sub = lv_label_create(empty_panel);
    lv_label_set_text(e_sub, "Tap Transfer to upload");
    lv_obj_set_style_text_color(e_sub, lv_color_hex(0x71717A), 0);
    lv_obj_set_style_text_font(e_sub, &lv_font_montserrat_14, 0);

    makeBtn(empty_panel, 216, 46, 0xE4E4E7, "Start Transfer", &lv_font_montserrat_16,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self) self->startTransferMode();
            }, this, nullptr, 0x09090B, 23);

    makeBtn(empty_panel, 144, 44, 0x1E1E22, "Exit", &lv_font_montserrat_16,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self && self->_on_exit) self->_on_exit(self->_exit_ctx);
            }, this);

    // 5. Tap overlay (Exif + Menu inside circular safe area, borderless minimal scrim)
    _overlay_backdrop = lv_obj_create(_screen);
    lv_obj_set_size(_overlay_backdrop, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(_overlay_backdrop, 0, 0);
    lv_obj_set_style_bg_color(_overlay_backdrop, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_overlay_backdrop, LV_OPA_80, 0);
    lv_obj_set_style_border_width(_overlay_backdrop, 0, 0);
    lv_obj_set_style_radius(_overlay_backdrop, 0, 0);
    lv_obj_set_style_pad_all(_overlay_backdrop, 0, 0);
    lv_obj_clear_flag(_overlay_backdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_overlay_backdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_overlay_backdrop, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(_overlay_backdrop, [](lv_event_t *e) {
        auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
        if (self && lv_event_get_target(e) == self->_overlay_backdrop) {
            self->showOverlay(false);
        }
    }, LV_EVENT_CLICKED, this);

    _overlay_card = lv_obj_create(_overlay_backdrop);
    lv_obj_set_size(_overlay_card, 324, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(_overlay_card, 368, 0);
    lv_obj_center(_overlay_card);
    lv_obj_set_style_bg_opa(_overlay_card, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(_overlay_card, 0, 0);
    lv_obj_set_style_pad_all(_overlay_card, 4, 0);
    lv_obj_set_style_pad_row(_overlay_card, 5, 0);
    lv_obj_set_flex_flow(_overlay_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_overlay_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(_overlay_card, LV_OBJ_FLAG_SCROLLABLE);

    _lbl_page = lv_label_create(_overlay_card);
    lv_obj_set_style_text_color(_lbl_page, lv_color_hex(0xA1A1AA), 0);
    lv_obj_set_style_text_font(_lbl_page, &lv_font_montserrat_14, 0);

    auto makeExifLbl = [&](const lv_font_t *f, uint32_t col, bool wrap) {
        lv_obj_t *l = lv_label_create(_overlay_card);
        lv_obj_set_width(l, 296);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
        lv_obj_set_style_text_font(l, f, 0);
        if (wrap) {
            lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
            lv_obj_set_style_max_height(l, 36, 0);
        } else {
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        }
        return l;
    };

    _lbl_exif_cam = makeExifLbl(&lv_font_montserrat_16, 0xFFFFFF, false);
    _lbl_exif_lens = makeExifLbl(&lv_font_montserrat_12, 0xA1A1AA, false);
    _lbl_exif_exp = makeExifLbl(&lv_font_montserrat_14, 0xE4E4E7, false);
    _lbl_exif_date = makeExifLbl(&lv_font_montserrat_12, 0x71717A, false);
    _lbl_exif_memo = makeExifLbl(&lv_font_montserrat_12, 0xD4D4D8, true);
    _lbl_exif_none = makeExifLbl(&lv_font_montserrat_14, 0x71717A, false);
    lv_label_set_text(_lbl_exif_none, "No Exif Data");

    // Subtle divider
    lv_obj_t *div = lv_obj_create(_overlay_card);
    lv_obj_set_size(div, 180, 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(0x27272A), 0);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_set_style_pad_all(div, 0, 0);

    // Row 1 buttons: [Slide: ON/OFF] [10s] [Transfer]
    lv_obj_t *row1 = lv_obj_create(_overlay_card);
    lv_obj_set_size(row1, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row1, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row1, 0, 0);
    lv_obj_set_style_pad_top(row1, 4, 0);
    lv_obj_set_style_pad_bottom(row1, 0, 0);
    lv_obj_set_style_pad_left(row1, 0, 0);
    lv_obj_set_style_pad_right(row1, 0, 0);
    lv_obj_set_style_pad_column(row1, 8, 0);
    lv_obj_set_flex_flow(row1, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row1, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(row1, LV_OBJ_FLAG_SCROLLABLE);

    _btn_mode = makeBtn(row1, 114, 44, 0x1E1E22, "Slide: OFF", &lv_font_montserrat_14,
                        [](lv_event_t *e) {
                            auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                            if (!self) return;
                            self->_prefs.slideshow = !self->_prefs.slideshow;
                            PhotoStore::instance().savePrefs(self->_prefs);
                            self->updateModeButtons();
                            self->syncSlideshowTimer();
                            self->resetOverlayTimer();
                        }, this, &_lbl_mode);

    _btn_interval = makeBtn(row1, 56, 44, 0x1E1E22, "10s", &lv_font_montserrat_14,
                            [](lv_event_t *e) {
                                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                                if (!self) return;
                                static const uint16_t kOpts[4] = {5, 10, 30, 60};
                                int idx = 0;
                                for (int i = 0; i < 4; ++i) {
                                    if (kOpts[i] == self->_prefs.slide_sec) { idx = i; break; }
                                }
                                self->_prefs.slide_sec = kOpts[(idx + 1) % 4];
                                PhotoStore::instance().savePrefs(self->_prefs);
                                self->updateModeButtons();
                                self->syncSlideshowTimer();
                                self->resetOverlayTimer();
                            }, this, &_lbl_interval);

    makeBtn(row1, 106, 44, 0xE4E4E7, "Transfer", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self) self->startTransferMode();
            }, this, nullptr, 0x09090B);

    // Row 2 buttons: [Delete] [Exit]
    lv_obj_t *row2 = lv_obj_create(_overlay_card);
    lv_obj_set_size(row2, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row2, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row2, 0, 0);
    lv_obj_set_style_pad_top(row2, 2, 0);
    lv_obj_set_style_pad_bottom(row2, 0, 0);
    lv_obj_set_style_pad_left(row2, 0, 0);
    lv_obj_set_style_pad_right(row2, 0, 0);
    lv_obj_set_style_pad_column(row2, 10, 0);
    lv_obj_set_flex_flow(row2, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row2, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(row2, LV_OBJ_FLAG_SCROLLABLE);

    makeBtn(row2, 114, 42, 0x2A1416, "Delete", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self) self->showDeleteModal(true);
            }, this, nullptr, 0xFCA5A5, 21);

    makeBtn(row2, 114, 42, 0x1E1E22, "Exit", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self && self->_on_exit) self->_on_exit(self->_exit_ctx);
            }, this, nullptr, 0xE4E4E7, 21);

    // 6. Delete confirmation modal with fullscreen dark backdrop
    _del_backdrop = lv_obj_create(_screen);
    lv_obj_set_size(_del_backdrop, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(_del_backdrop, 0, 0);
    lv_obj_set_style_bg_color(_del_backdrop, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_del_backdrop, LV_OPA_80, 0);
    lv_obj_set_style_border_width(_del_backdrop, 0, 0);
    lv_obj_set_style_radius(_del_backdrop, 0, 0);
    lv_obj_set_style_pad_all(_del_backdrop, 0, 0);
    lv_obj_clear_flag(_del_backdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_del_backdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_del_backdrop, LV_OBJ_FLAG_HIDDEN);

    _del_modal = lv_obj_create(_del_backdrop);
    lv_obj_set_size(_del_modal, 280, 144);
    lv_obj_center(_del_modal);
    lv_obj_set_style_bg_color(_del_modal, lv_color_hex(0x121214), 0);
    lv_obj_set_style_bg_opa(_del_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(_del_modal, lv_color_hex(0x27272A), 0);
    lv_obj_set_style_border_width(_del_modal, 1, 0);
    lv_obj_set_style_radius(_del_modal, 20, 0);
    lv_obj_set_flex_flow(_del_modal, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_del_modal, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_del_modal, 16, 0);
    lv_obj_clear_flag(_del_modal, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *dm_lbl = lv_label_create(_del_modal);
    lv_label_set_text(dm_lbl, "Delete this photo?");
    lv_obj_set_style_text_color(dm_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(dm_lbl, &lv_font_montserrat_18, 0);

    lv_obj_t *dm_row = lv_obj_create(_del_modal);
    lv_obj_set_size(dm_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(dm_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(dm_row, 0, 0);
    lv_obj_set_style_pad_all(dm_row, 0, 0);
    lv_obj_set_style_pad_column(dm_row, 10, 0);
    lv_obj_set_flex_flow(dm_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dm_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(dm_row, LV_OBJ_FLAG_SCROLLABLE);

    makeBtn(dm_row, 110, 44, 0x1E1E22, "Cancel", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self) {
                    self->showDeleteModal(false);
                    self->resetOverlayTimer();
                }
            }, this);

    makeBtn(dm_row, 110, 44, 0x2A1416, "Delete", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (!self || self->_photos.empty()) return;
                std::string del_id = self->_photos[self->_index].id;
                PhotoStore::instance().deletePhoto(del_id);
                self->showDeleteModal(false);
                self->showOverlay(false);
                size_t prev_idx = self->_index;
                self->_photos = PhotoStore::instance().listPhotos();
                if (self->_photos.empty()) {
                    self->_index = 0;
                    self->setViewMode(ViewMode::EMPTY);
                } else {
                    self->_index = std::min(prev_idx, self->_photos.size() - 1);
                    self->setViewMode(ViewMode::VIEWER);
                    self->showCurrentPhoto();
                }
            }, this, nullptr, 0xFCA5A5);

    // 7. Transfer mode screen: borderless pure-black circular layout
    _transfer_box = lv_obj_create(_screen);
    lv_obj_set_size(_transfer_box, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(_transfer_box, 0, 0);
    lv_obj_set_style_bg_color(_transfer_box, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_transfer_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(_transfer_box, 0, 0);
    lv_obj_set_style_radius(_transfer_box, 0, 0);
    lv_obj_set_style_pad_all(_transfer_box, 0, 0);
    lv_obj_clear_flag(_transfer_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_transfer_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_transfer_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *tx_card = lv_obj_create(_transfer_box);
    lv_obj_set_size(tx_card, 320, LV_SIZE_CONTENT);
    lv_obj_center(tx_card);
    lv_obj_set_style_bg_opa(tx_card, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(tx_card, 0, 0);
    lv_obj_set_style_pad_all(tx_card, 4, 0);
    lv_obj_set_style_pad_row(tx_card, 6, 0);
    lv_obj_set_flex_flow(tx_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tx_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(tx_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *tx_hdr = lv_label_create(tx_card);
    lv_label_set_text(tx_hdr, "TRANSFER MODE");
    lv_obj_set_style_text_color(tx_hdr, lv_color_hex(0x71717A), 0);
    lv_obj_set_style_text_font(tx_hdr, &lv_font_montserrat_12, 0);

    _lbl_tx_ssid = lv_label_create(tx_card);
    lv_label_set_text(_lbl_tx_ssid, "PhotoOrb-0000");
    lv_obj_set_width(_lbl_tx_ssid, 280);
    lv_obj_set_style_text_align(_lbl_tx_ssid, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_tx_ssid, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(_lbl_tx_ssid, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(_lbl_tx_ssid, &lv_font_montserrat_20, 0);

    _lbl_tx_url = lv_label_create(tx_card);
    lv_label_set_text(_lbl_tx_url, "http://192.168.4.1");
    lv_obj_set_width(_lbl_tx_url, 280);
    lv_obj_set_style_text_align(_lbl_tx_url, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(_lbl_tx_url, lv_color_hex(0xA1A1AA), 0);
    lv_obj_set_style_text_font(_lbl_tx_url, &lv_font_montserrat_14, 0);

    _tx_code_card = lv_obj_create(tx_card);
    lv_obj_set_size(_tx_code_card, 164, 72);
    lv_obj_set_style_bg_color(_tx_code_card, lv_color_hex(0x121214), 0);
    lv_obj_set_style_bg_opa(_tx_code_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(_tx_code_card, lv_color_hex(0x27272A), 0);
    lv_obj_set_style_border_width(_tx_code_card, 1, 0);
    lv_obj_set_style_radius(_tx_code_card, 18, 0);
    lv_obj_set_style_pad_all(_tx_code_card, 0, 0);
    lv_obj_clear_flag(_tx_code_card, LV_OBJ_FLAG_SCROLLABLE);

    _lbl_tx_code = lv_label_create(_tx_code_card);
    lv_label_set_text(_lbl_tx_code, "00");
    lv_obj_set_style_text_color(_lbl_tx_code, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(_lbl_tx_code, &lv_font_montserrat_44, 0);
    lv_obj_center(_lbl_tx_code);

    _tx_qr_box = lv_obj_create(tx_card);
    lv_obj_set_size(_tx_qr_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(_tx_qr_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(_tx_qr_box, 0, 0);
    lv_obj_set_style_pad_ver(_tx_qr_box, 4, 0);
    lv_obj_set_style_pad_hor(_tx_qr_box, 0, 0);
    lv_obj_set_style_pad_row(_tx_qr_box, 6, 0);
    lv_obj_set_flex_flow(_tx_qr_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_tx_qr_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(_tx_qr_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_tx_qr_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *qr_frame = lv_obj_create(_tx_qr_box);
    lv_obj_set_size(qr_frame, 148, 148);
    lv_obj_set_style_bg_color(qr_frame, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(qr_frame, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(qr_frame, 0, 0);
    lv_obj_set_style_radius(qr_frame, 14, 0);
    lv_obj_set_style_pad_all(qr_frame, 6, 0);
    lv_obj_clear_flag(qr_frame, LV_OBJ_FLAG_SCROLLABLE);

    _tx_qrcode = lv_qrcode_create(qr_frame);
    lv_qrcode_set_size(_tx_qrcode, 136);
    lv_qrcode_set_dark_color(_tx_qrcode, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(_tx_qrcode, lv_color_hex(0xFFFFFF));
    lv_qrcode_set_quiet_zone(_tx_qrcode, true);
    lv_obj_center(_tx_qrcode);

    lv_obj_t *qr_cap = lv_label_create(_tx_qr_box);
    lv_label_set_text(qr_cap, "Scan to join Wi-Fi");
    lv_obj_set_style_text_color(qr_cap, lv_color_hex(0xA1A1AA), 0);
    lv_obj_set_style_text_font(qr_cap, &lv_font_montserrat_12, 0);

    _lbl_tx_status = lv_label_create(tx_card);
    lv_label_set_text(_lbl_tx_status, "Waiting for Wi-Fi...");
    lv_obj_set_width(_lbl_tx_status, 280);
    lv_obj_set_style_text_align(_lbl_tx_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_tx_status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(_lbl_tx_status, lv_color_hex(0xD4D4D8), 0);
    lv_obj_set_style_text_font(_lbl_tx_status, &lv_font_montserrat_14, 0);

    _lbl_tx_storage = lv_label_create(tx_card);
    lv_label_set_text(_lbl_tx_storage, "0 photos");
    lv_obj_set_width(_lbl_tx_storage, 260);
    lv_obj_set_style_text_align(_lbl_tx_storage, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_tx_storage, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(_lbl_tx_storage, lv_color_hex(0x71717A), 0);
    lv_obj_set_style_text_font(_lbl_tx_storage, &lv_font_montserrat_12, 0);

    lv_obj_t *tx_btn_row = lv_obj_create(tx_card);
    lv_obj_set_size(tx_btn_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(tx_btn_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(tx_btn_row, 0, 0);
    lv_obj_set_style_pad_top(tx_btn_row, 4, 0);
    lv_obj_set_style_pad_bottom(tx_btn_row, 0, 0);
    lv_obj_set_style_pad_left(tx_btn_row, 0, 0);
    lv_obj_set_style_pad_right(tx_btn_row, 0, 0);
    lv_obj_set_style_pad_column(tx_btn_row, 10, 0);
    lv_obj_set_flex_flow(tx_btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tx_btn_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(tx_btn_row, LV_OBJ_FLAG_SCROLLABLE);

    makeBtn(tx_btn_row, 122, 44, 0x1E1E22, "Wi-Fi QR", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self) self->setTransferQrMode(!self->_tx_qr_mode);
            }, this, &_lbl_tx_qr_btn);

    makeBtn(tx_btn_row, 112, 44, 0x2A1416, "STOP", &lv_font_montserrat_14,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
                if (self) self->stopTransferMode();
            }, this, nullptr, 0xFCA5A5);

    // 8. First-time viewer gesture hint pill (auto-hides after 3.5s)
    _hint_pill = lv_obj_create(_screen);
    lv_obj_set_size(_hint_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(_hint_pill, LV_ALIGN_BOTTOM_MID, 0, -34);
    lv_obj_set_style_bg_color(_hint_pill, lv_color_hex(0x121214), 0);
    lv_obj_set_style_bg_opa(_hint_pill, LV_OPA_90, 0);
    lv_obj_set_style_border_color(_hint_pill, lv_color_hex(0x27272A), 0);
    lv_obj_set_style_border_width(_hint_pill, 1, 0);
    lv_obj_set_style_radius(_hint_pill, 999, 0);
    lv_obj_set_style_pad_hor(_hint_pill, 14, 0);
    lv_obj_set_style_pad_ver(_hint_pill, 6, 0);
    lv_obj_clear_flag(_hint_pill, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(_hint_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_hint_pill, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *hint_lbl = lv_label_create(_hint_pill);
    lv_label_set_text(hint_lbl, "Swipe: Next  |  Tap: Menu");
    lv_obj_set_style_text_color(hint_lbl, lv_color_hex(0xD4D4D8), 0);
    lv_obj_set_style_text_font(hint_lbl, &lv_font_montserrat_12, 0);

    _hint_shown = false;
    updateModeButtons();
    reloadPhotosAndDisplay(_prefs.last_id);
    return true;
}

void PhotoOrbUi::destroy(void)
{
    _screen = nullptr;
    stopTransferMode();

    if (_slideshow_timer) {
        lv_timer_del(_slideshow_timer);
        _slideshow_timer = nullptr;
    }
    if (_overlay_timer) {
        lv_timer_del(_overlay_timer);
        _overlay_timer = nullptr;
    }
    if (_transfer_timer) {
        lv_timer_del(_transfer_timer);
        _transfer_timer = nullptr;
    }
    if (_hint_timer) {
        lv_timer_del(_hint_timer);
        _hint_timer = nullptr;
    }

    _decoder.releaseBuffers();
    _photos.clear();

    _screen = nullptr;
    _img_obj = nullptr;
    _corrupt_box = nullptr;
    _lbl_corrupt_id = nullptr;
    _touch_layer = nullptr;
    _empty_box = nullptr;
    _overlay_backdrop = nullptr;
    _overlay_card = nullptr;
    _del_backdrop = nullptr;
    _del_modal = nullptr;
    _transfer_box = nullptr;
    _tx_code_card = nullptr;
    _tx_qr_box = nullptr;
    _tx_qrcode = nullptr;
    _lbl_tx_qr_btn = nullptr;
    _lbl_tx_ssid = nullptr;
    _lbl_tx_url = nullptr;
    _lbl_tx_code = nullptr;
    _lbl_tx_status = nullptr;
    _lbl_tx_storage = nullptr;
    _hint_pill = nullptr;
    _hint_shown = false;
    _tx_qr_ssid.clear();
}

void PhotoOrbUi::onPause(void)
{
    _paused = true;
    if (_mode == ViewMode::TRANSFER) {
        stopTransferMode();
    }
    showOverlay(false);
    showDeleteModal(false);
    syncSlideshowTimer();
}

void PhotoOrbUi::onResume(void)
{
    _paused = false;
    reloadPhotosAndDisplay(_prefs.last_id);
}

bool PhotoOrbUi::handleBack(void)
{
    if (_del_backdrop && !lv_obj_has_flag(_del_backdrop, LV_OBJ_FLAG_HIDDEN)) {
        showDeleteModal(false);
        return true;
    }
    if (_overlay_backdrop && !lv_obj_has_flag(_overlay_backdrop, LV_OBJ_FLAG_HIDDEN)) {
        showOverlay(false);
        return true;
    }
    if (_mode == ViewMode::TRANSFER) {
        stopTransferMode();
        return true;
    }
    return false;
}

void PhotoOrbUi::reloadPhotosAndDisplay(const std::string &prefer_id)
{
    PhotoStore::instance().scan();
    _photos = PhotoStore::instance().listPhotos();

    if (_photos.empty()) {
        _index = 0;
        setViewMode(ViewMode::EMPTY);
        return;
    }

    _index = 0;
    if (!prefer_id.empty()) {
        for (size_t i = 0; i < _photos.size(); ++i) {
            if (_photos[i].id == prefer_id) {
                _index = i;
                break;
            }
        }
    }
    setViewMode(ViewMode::VIEWER);
    showCurrentPhoto();
}

void PhotoOrbUi::showCurrentPhoto(void)
{
    if (_photos.empty()) {
        setViewMode(ViewMode::EMPTY);
        return;
    }
    if (_index >= _photos.size()) {
        _index = 0;
    }

    const PhotoMeta &m = _photos[_index];
    std::string path = PhotoStore::makeJpegPath(m.id);
    if (_decoder.decodeFile(path.c_str(), _current_dsc)) {
        _corrupted_current = false;
        lv_image_set_src(_img_obj, &_current_dsc);
        lv_obj_clear_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
        if (!_hint_shown) {
            showHintOnce();
        }
    } else {
        _corrupted_current = true;
        lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(_lbl_corrupt_id, "ID: %s", m.id.c_str());
        lv_obj_clear_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
    }

    if (_prefs.last_id != m.id) {
        _prefs.last_id = m.id;
        PhotoStore::instance().savePrefs(_prefs);
    }
    updateOverlayContent();
}

void PhotoOrbUi::stepPhoto(int delta, bool from_slideshow)
{
    if (_photos.size() <= 1) {
        return;
    }
    const size_t n = _photos.size();
    if (!from_slideshow) {
        if (delta >= 0) {
            _index = (_index + static_cast<size_t>(delta)) % n;
        } else {
            _index = (_index + n - (static_cast<size_t>(-delta) % n)) % n;
        }
        showCurrentPhoto();
        syncSlideshowTimer();
        return;
    }

    // Slideshow skips corrupted files; stops if all fail
    for (size_t attempt = 0; attempt < n; ++attempt) {
        _index = (_index + 1) % n;
        showCurrentPhoto();
        if (!_corrupted_current) {
            return;
        }
    }
    // All photos corrupted -> auto-pause slideshow
    _prefs.slideshow = false;
    PhotoStore::instance().savePrefs(_prefs);
    updateModeButtons();
    syncSlideshowTimer();
}

void PhotoOrbUi::setViewMode(ViewMode mode)
{
    _mode = mode;
    if (!_img_obj) return;

    if (mode == ViewMode::VIEWER) {
        lv_obj_add_flag(_empty_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_transfer_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(_touch_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(_screen);
    } else if (mode == ViewMode::EMPTY) {
        hideHint();
        lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(_img_obj, nullptr);
        lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_touch_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_transfer_box, LV_OBJ_FLAG_HIDDEN);
        showOverlay(false);
        showDeleteModal(false);
        lv_obj_clear_flag(_empty_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(_empty_box);
        lv_obj_invalidate(_screen);
    } else { // TRANSFER
        hideHint();
        lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(_img_obj, nullptr);
        lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_touch_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_empty_box, LV_OBJ_FLAG_HIDDEN);
        showOverlay(false);
        showDeleteModal(false);
        lv_obj_clear_flag(_transfer_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(_transfer_box);
        lv_obj_invalidate(_screen);
    }
    syncSlideshowTimer();
}

void PhotoOrbUi::showOverlay(bool show)
{
    if (!_overlay_backdrop) return;
    if (show && _mode == ViewMode::VIEWER && !_photos.empty()) {
        hideHint();
        updateOverlayContent();
        updateModeButtons();
        lv_obj_clear_flag(_overlay_backdrop, LV_OBJ_FLAG_HIDDEN);
        resetOverlayTimer();
    } else {
        lv_obj_add_flag(_overlay_backdrop, LV_OBJ_FLAG_HIDDEN);
        if (_overlay_timer) {
            lv_timer_del(_overlay_timer);
            _overlay_timer = nullptr;
        }
    }
    syncSlideshowTimer();
}

void PhotoOrbUi::resetOverlayTimer(void)
{
    if (_overlay_timer) {
        lv_timer_del(_overlay_timer);
        _overlay_timer = nullptr;
    }
    if (_overlay_backdrop && !lv_obj_has_flag(_overlay_backdrop, LV_OBJ_FLAG_HIDDEN)) {
        _overlay_timer = lv_timer_create(onOverlayTimer, OVERLAY_AUTO_HIDE_MS, this);
        lv_timer_set_repeat_count(_overlay_timer, 1);
    }
}

void PhotoOrbUi::showDeleteModal(bool show)
{
    if (!_del_backdrop) return;
    if (show) {
        if (_overlay_timer) {
            lv_timer_del(_overlay_timer);
            _overlay_timer = nullptr;
        }
        lv_obj_clear_flag(_del_backdrop, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(_del_backdrop);
    } else {
        lv_obj_add_flag(_del_backdrop, LV_OBJ_FLAG_HIDDEN);
    }
    if (_screen) {
        lv_obj_invalidate(_screen);
    }
    syncSlideshowTimer();
}

void PhotoOrbUi::updateOverlayContent(void)
{
    if (_photos.empty() || !_lbl_page) return;
    const PhotoMeta &m = _photos[_index];
    lv_label_set_text_fmt(_lbl_page, "%u / %u", static_cast<unsigned>(_index + 1), static_cast<unsigned>(_photos.size()));

    auto setRow = [](lv_obj_t *lbl, const std::string &val) {
        if (val.empty()) {
            lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(lbl, val.c_str());
            lv_obj_clear_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        }
    };

    std::string exp;
    auto appendExp = [&](const std::string &s) {
        if (s.empty()) return;
        if (!exp.empty()) exp += "  ";
        exp += s;
    };
    appendExp(m.focal_length);
    appendExp(m.aperture);
    appendExp(m.shutter);
    appendExp(m.iso);

    setRow(_lbl_exif_cam, m.camera);
    setRow(_lbl_exif_lens, m.lens);
    setRow(_lbl_exif_exp, exp);
    setRow(_lbl_exif_date, m.date);
    setRow(_lbl_exif_memo, m.memo);

    bool any = !m.camera.empty() || !m.lens.empty() || !exp.empty() || !m.date.empty() || !m.memo.empty();
    if (any) {
        lv_obj_add_flag(_lbl_exif_none, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(_lbl_exif_none, LV_OBJ_FLAG_HIDDEN);
    }
}

void PhotoOrbUi::updateModeButtons(void)
{
    if (_lbl_mode) {
        lv_label_set_text(_lbl_mode, _prefs.slideshow ? "Slide: ON" : "Slide: OFF");
        lv_obj_set_style_text_color(_lbl_mode, lv_color_hex(_prefs.slideshow ? 0x09090B : 0xE4E4E7), 0);
    }
    if (_btn_mode) {
        lv_obj_set_style_bg_color(_btn_mode, lv_color_hex(_prefs.slideshow ? 0xE4E4E7 : 0x1E1E22), 0);
    }
    if (_lbl_interval) {
        lv_label_set_text_fmt(_lbl_interval, "%us", static_cast<unsigned>(_prefs.slide_sec));
    }
    if (_btn_interval) {
        lv_obj_set_style_opa(_btn_interval, _prefs.slideshow ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

void PhotoOrbUi::syncSlideshowTimer(void)
{
    if (_slideshow_timer) {
        lv_timer_del(_slideshow_timer);
        _slideshow_timer = nullptr;
    }

    const bool overlay_open = _overlay_backdrop && !lv_obj_has_flag(_overlay_backdrop, LV_OBJ_FLAG_HIDDEN);
    const bool modal_open = _del_backdrop && !lv_obj_has_flag(_del_backdrop, LV_OBJ_FLAG_HIDDEN);

    if (!_paused && _mode == ViewMode::VIEWER && _prefs.slideshow && !overlay_open && !modal_open && _photos.size() > 1) {
        _slideshow_timer = lv_timer_create(onSlideshowTimer, static_cast<uint32_t>(_prefs.slide_sec) * 1000U, this);
    }
}

void PhotoOrbUi::startTransferMode(void)
{
    if (_mode == ViewMode::TRANSFER) {
        return;
    }
    _tx_prev_sta = false;
    _tx_qr_ssid.clear();
    setTransferQrMode(false);
    setViewMode(ViewMode::TRANSFER);
    if (!_server.start(onServerStateChanged, onServerStopRequested, this)) {
        ESP_LOGE(TAG, "Failed to start TransferServer");
        reloadPhotosAndDisplay(_prefs.last_id);
        return;
    }
    if (!_transfer_timer) {
        _transfer_timer = lv_timer_create(onTransferTickTimer, 1000, this);
    }
    refreshTransferUi();
}

void PhotoOrbUi::setTransferQrMode(bool show_qr)
{
    _tx_qr_mode = show_qr;
    auto toggleObj = [show_qr](lv_obj_t *obj, bool hide_when_qr) {
        if (!obj) return;
        const bool hide = show_qr ? hide_when_qr : !hide_when_qr;
        if (hide) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    };
    toggleObj(_tx_code_card, true);
    toggleObj(_lbl_tx_url, true);
    toggleObj(_lbl_tx_status, true);
    toggleObj(_lbl_tx_storage, true);
    toggleObj(_tx_qr_box, false);
    if (_lbl_tx_qr_btn) {
        lv_label_set_text(_lbl_tx_qr_btn, show_qr ? "Show Code" : "Wi-Fi QR");
    }
    if (_screen) {
        lv_obj_invalidate(_screen);
    }
}

void PhotoOrbUi::showHintOnce(void)
{
    if (!_hint_pill || _hint_shown) return;
    _hint_shown = true;
    lv_obj_clear_flag(_hint_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(_hint_pill);
    if (_hint_timer) {
        lv_timer_del(_hint_timer);
    }
    _hint_timer = lv_timer_create(onHintTimer, 3500, this);
    lv_timer_set_repeat_count(_hint_timer, 1);
}

void PhotoOrbUi::hideHint(void)
{
    if (_hint_timer) {
        lv_timer_del(_hint_timer);
        _hint_timer = nullptr;
    }
    if (_hint_pill) {
        lv_obj_add_flag(_hint_pill, LV_OBJ_FLAG_HIDDEN);
    }
}

void PhotoOrbUi::stopTransferMode(void)
{
    if (_transfer_timer) {
        lv_timer_del(_transfer_timer);
        _transfer_timer = nullptr;
    }
    if (_server.isRunning()) {
        _server.stop();
    }
    if (_screen && _mode == ViewMode::TRANSFER) {
        // Prefer latest photo if any new ones were uploaded
        PhotoStore::instance().scan();
        auto list = PhotoStore::instance().listPhotos();
        std::string target = list.empty() ? "" : list.back().id;
        reloadPhotosAndDisplay(target);
    }
}

void PhotoOrbUi::refreshTransferUi(void)
{
    if (!_transfer_box || _mode != ViewMode::TRANSFER) {
        return;
    }
    TransferUiState st = _server.getUiState();
    lv_label_set_text(_lbl_tx_ssid, st.ssid.c_str());
    lv_label_set_text(_lbl_tx_code, st.code.c_str());
    lv_label_set_text(_lbl_tx_status, st.status_text.c_str());

    if (!st.ssid.empty() && st.ssid != _tx_qr_ssid && _tx_qrcode) {
        std::string qr_payload = "WIFI:T:nopass;S:" + st.ssid + ";;";
        lv_qrcode_update(_tx_qrcode, qr_payload.c_str(), static_cast<uint32_t>(qr_payload.size()));
        _tx_qr_ssid = st.ssid;
    }
    if (st.sta_connected && !_tx_prev_sta && _tx_qr_mode) {
        setTransferQrMode(false);
    }
    _tx_prev_sta = st.sta_connected;

    StorageInfo si = PhotoStore::instance().getStorageInfo();
    const unsigned free_mb_x10 = static_cast<unsigned>((si.free_bytes * 10ULL) / (1024ULL * 1024ULL));
    lv_label_set_text_fmt(
        _lbl_tx_storage, "%u photos | %u.%u MB free",
        static_cast<unsigned>(si.photo_count), free_mb_x10 / 10U, free_mb_x10 % 10U
    );
}

void PhotoOrbUi::onTouchEvent(lv_event_t *e)
{
    auto *self = static_cast<PhotoOrbUi *>(lv_event_get_user_data(e));
    if (!self || self->_mode != ViewMode::VIEWER) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;

    lv_point_t pt = {};
    lv_indev_get_point(indev, &pt);

    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        self->hideHint();
        self->_press_pt = pt;
        self->_pressing = true;
    } else if (code == LV_EVENT_RELEASED && self->_pressing) {
        self->_pressing = false;
        const int dx = pt.x - self->_press_pt.x;
        const int dy = pt.y - self->_press_pt.y;
        const int adx = std::abs(dx);
        const int ady = std::abs(dy);

        if (adx >= 50 && adx * 2 > ady * 3) {
            self->stepPhoto(dx < 0 ? 1 : -1, false);
        } else if (adx < 15 && ady < 15) {
            const bool is_hidden = lv_obj_has_flag(self->_overlay_backdrop, LV_OBJ_FLAG_HIDDEN);
            self->showOverlay(is_hidden);
        }
    }
}

void PhotoOrbUi::onSlideshowTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoOrbUi *>(lv_timer_get_user_data(t));
    if (self) {
        self->stepPhoto(1, true);
    }
}

void PhotoOrbUi::onOverlayTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoOrbUi *>(lv_timer_get_user_data(t));
    if (self) {
        self->_overlay_timer = nullptr;
        self->showOverlay(false);
    }
}

void PhotoOrbUi::onTransferTickTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoOrbUi *>(lv_timer_get_user_data(t));
    if (!self) return;
    if (self->_server.tick()) {
        self->stopTransferMode();
        return;
    }
    self->refreshTransferUi();
}

void PhotoOrbUi::onHintTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoOrbUi *>(lv_timer_get_user_data(t));
    if (self) {
        self->_hint_timer = nullptr;
        if (self->_hint_pill) {
            lv_obj_add_flag(self->_hint_pill, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void PhotoOrbUi::onServerStateChanged(void *user_data)
{
    auto *self = static_cast<PhotoOrbUi *>(user_data);
    if (self) {
        self->refreshTransferUi();
    }
}

void PhotoOrbUi::onServerStopRequested(void *user_data)
{
    auto *self = static_cast<PhotoOrbUi *>(user_data);
    if (self) {
        self->stopTransferMode();
    }
}

} // namespace photo_orb
