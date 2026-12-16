#pragma once

#include "lvgl.h"

LV_FONT_DECLARE(orb_font_hero_68);
LV_FONT_DECLARE(orb_font_icons_22);
LV_FONT_DECLARE(orb_font_icons_16);
LV_FONT_DECLARE(orb_font_jp_12);
LV_FONT_DECLARE(orb_font_jp_16);

// Lucide-style monochrome icon UTF-8 codepoints (U+E900 .. U+E913)
#define ORB_ICON_ARROW_LEFT  "\xEE\xA4\x80"
#define ORB_ICON_X           "\xEE\xA4\x81"
#define ORB_ICON_CHECK       "\xEE\xA4\x82"
#define ORB_ICON_PLAY        "\xEE\xA4\x83"
#define ORB_ICON_PAUSE       "\xEE\xA4\x84"
#define ORB_ICON_SETTINGS    "\xEE\xA4\x85"
#define ORB_ICON_HOME        "\xEE\xA4\x86"
#define ORB_ICON_TIMER       "\xEE\xA4\x87"
#define ORB_ICON_IMAGE_PLUS  "\xEE\xA4\x88"
#define ORB_ICON_TRASH_2     "\xEE\xA4\x89"
#define ORB_ICON_FLAME       "\xEE\xA4\x8A"
#define ORB_ICON_WIFI        "\xEE\xA4\x8B"
#define ORB_ICON_KEY_ROUND   "\xEE\xA4\x8C"
#define ORB_ICON_SUN         "\xEE\xA4\x8D"
#define ORB_ICON_CLOCK       "\xEE\xA4\x8E"
#define ORB_ICON_MOON        "\xEE\xA4\x8F"
#define ORB_ICON_BATTERY     "\xEE\xA4\x90"
#define ORB_ICON_HARD_DRIVE  "\xEE\xA4\x91"
#define ORB_ICON_MINUS       "\xEE\xA4\x92"
#define ORB_ICON_PLUS        "\xEE\xA4\x93"
#define ORB_ICON_GLOBE       "\xEE\xA4\x94"
#define ORB_ICON_COMPASS     "\xEE\xA4\x95"
#define ORB_ICON_CLOUD_DOWN  "\xEE\xA4\x96"
#define ORB_ICON_LOCK        "\xEE\xA4\x97"
#define ORB_ICON_REFRESH     "\xEE\xA4\x98"
#define ORB_ICON_DRV_SINGLE  "\xEE\xA4\x99"
#define ORB_ICON_DRV_CONT    "\xEE\xA4\x9A"
#define ORB_ICON_DRV_TIMER   "\xEE\xA4\x9B"
#define ORB_ICON_DRV_BRK     "\xEE\xA4\x9C"
#define ORB_ICON_PLUS_MINUS  "\xEE\xA4\x9D"
#define ORB_ICON_CAMERA      "\xEE\xA4\x9E"

#define ORB_BULLET           "\xE2\x80\xA2"

namespace orb_ui {

constexpr lv_coord_t SCREEN_SIZE = 466;

// v2 Unified Color Tokens (DESIGN_SYSTEM.md §4)
constexpr uint32_t COL_BG              = 0x000000;
constexpr uint32_t COL_SURFACE         = 0x18181B;
constexpr uint32_t COL_SURFACE_ALT     = 0x27272A;
constexpr uint32_t COL_SURFACE_PRESSED = 0x3F3F46;
constexpr uint32_t COL_ACCENT          = 0x0EA5E9;
constexpr uint32_t COL_ACCENT_PRESSED  = 0x0284C7;
constexpr uint32_t COL_ACCENT_TEXT     = 0x38BDF8;
constexpr uint32_t COL_DANGER_BG       = 0x360E15; // rgba(244,63,94,0.22) over #000000
constexpr uint32_t COL_DANGER_PRESSED  = 0x4C151F;
constexpr uint32_t COL_DANGER_TEXT     = 0xFDA4AF;
constexpr uint32_t COL_TEXT_PRIMARY    = 0xFFFFFF;
constexpr uint32_t COL_TEXT_SPEC       = 0xE4E4E7;
constexpr uint32_t COL_TEXT_META       = 0xA1A1AA;

/** Reset an lv_obj container to strict borderless, shadowless, non-scrollable defaults. */
inline void styleFlatContainer(lv_obj_t *obj, uint32_t bg_hex = COL_BG, lv_opa_t opa = LV_OPA_TRANSP,
                               lv_coord_t radius = 0, lv_coord_t pad = 0)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_opa(obj, opa, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_pad_all(obj, pad, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

/** Create a circular monochrome icon-only button (46x46 or 48x48, border_width = 0). */
inline lv_obj_t *makeCircleIconBtn(lv_obj_t *parent, lv_coord_t size, uint32_t bg_hex, uint32_t pressed_hex,
                                   const char *icon_utf8, uint32_t icon_hex, lv_event_cb_t cb, void *user_data,
                                   lv_obj_t **out_lbl = nullptr)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, size, size);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(pressed_hex), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_outline_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, icon_utf8);
    lv_obj_set_style_text_font(lbl, &orb_font_icons_22, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(icon_hex), 0);
    lv_obj_center(lbl);
    if (out_lbl) {
        *out_lbl = lbl;
    }
    return btn;
}

/** Create a borderless capsule pill button with optional leading 16px Lucide icon + ASCII label. */
inline lv_obj_t *makeCapsuleBtn(lv_obj_t *parent, lv_coord_t w, lv_coord_t h, uint32_t bg_hex, uint32_t pressed_hex,
                                const char *icon_utf8, const char *text, const lv_font_t *text_font,
                                uint32_t fg_hex, lv_event_cb_t cb, void *user_data,
                                lv_obj_t **out_lbl = nullptr, lv_obj_t **out_icon = nullptr)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(pressed_hex), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_outline_width(btn, 0, 0);
    lv_obj_set_style_pad_hor(btn, 14, 0);
    lv_obj_set_style_pad_ver(btn, 0, 0);
    lv_obj_set_style_pad_column(btn, 8, 0);
    lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }

    if (icon_utf8 && icon_utf8[0] != '\0') {
        lv_obj_t *ic = lv_label_create(btn);
        lv_label_set_text(ic, icon_utf8);
        lv_obj_set_style_text_font(ic, &orb_font_icons_16, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(fg_hex), 0);
        if (out_icon) {
            *out_icon = ic;
        }
    }

    if (text && text[0] != '\0') {
        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, text);
        lv_obj_set_style_text_font(lbl, text_font, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(fg_hex), 0);
        if (out_lbl) {
            *out_lbl = lbl;
        }
    }
    return btn;
}

/** Initialize a static vertical bottom-scrim gradient descriptor (transparent top -> black bottom). */
inline void initBottomScrimGrad(lv_grad_dsc_t &grad, lv_opa_t bottom_opa)
{
    grad = {};
    grad.dir = LV_GRAD_DIR_VER;
    grad.stops_count = 2;
    grad.stops[0].color = lv_color_hex(COL_BG);
    grad.stops[0].opa = LV_OPA_TRANSP;
    grad.stops[0].frac = 0;
    grad.stops[1].color = lv_color_hex(COL_BG);
    grad.stops[1].opa = bottom_opa;
    grad.stops[1].frac = 255;
}

} // namespace orb_ui
