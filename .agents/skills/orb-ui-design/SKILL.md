---
name: orb-ui-design
description: >-
  Use this skill whenever designing, modifying, reviewing, or adding on-device LVGL UI
  for this 466x466 circular AMOLED device (including Photo, Settings, the launcher or
  status bar, and any new apps such as a cat app).
---

# Orb Circular AMOLED UI Design Skill

Follow this workflow before designing or editing any on-device UI in this repository.

## Steps

1. **Read the shared circular design system first**:
   - [DESIGN_SYSTEM.md](../../../docs/system/DESIGN_SYSTEM.md)
   - Check the 466×466 circular safe zone (`r <= 185 px` tap-center guideline, chord width `w(y)` with `>= 16 px` bezel margin, scroll `pad_bottom = 64–86 px`), v2 palette (`#000000` / `#18181B` / `#27272A` / `#0EA5E9` / `#38BDF8` / rose danger), strict `border_width = 0`, Lucide icon-first rules (`>= 46×46 px`, `gap >= 14 px`), 4-tier ASCII typography (Hero/Title/Spec/Meta), and `App::Config` templates (`SHOW_FIXED` utility vs `HIDE` fullscreen).

2. **Read the target app's UI specification (or create one for a new app)**:
   - Photo app UI: [docs/apps/photo/UI.md](../../../docs/apps/photo/UI.md) (and [SPEC.md](../../../docs/apps/photo/SPEC.md) for functional/API behavior)
   - Settings app UI: [docs/apps/settings/UI.md](../../../docs/apps/settings/UI.md)
   - New app (e.g., `cat`): create `docs/apps/<app_name>/UI.md` before writing LVGL code, and select an `App::Config` mode from `DESIGN_SYSTEM.md`.

3. **Enforce hardware and LVGL invariants during implementation**:
   - Never modify `components/brookesia_core/`; keep `enable_navigation_gesture = 0` and provide an explicit touch `Back` or `Exit` control calling `notifyCoreClosed()`.
   - Use a single view transition function (`show_view(view_id)`) where every screen/overlay/modal is an independent root container hidden via `LV_OBJ_FLAG_HIDDEN`. When switching fullscreen modes over an active `lv_image`, use a `466×466` `LV_OPA_COVER` (`#000000`) container, clear image sources (`lv_image_set_src(..., nullptr)`), call `lv_obj_move_foreground(...)`, and call `lv_obj_invalidate(screen)`.
   - Never call LVGL APIs directly from non-LVGL tasks; use `lv_async_call()` or `LvLockGuard`.
   - Delete all created `lv_timer_t` timers and null widget pointers in `close()` / `cleanResource()`.
   - **Prevent `wifi out of ram` (internal SRAM exhaustion)**: Under `LV_USE_CLIB_MALLOC=y` + `SPIRAM_MALLOC_ALWAYSINTERNAL=512`, every small `lv_obj_t` consumes internal SRAM. In any Wi-Fi-using app, **NEVER pre-create secondary views** (Settings, Gallery, Wi-Fi list, Keyboard, Keypad, Modals) in `begin()` before Wi-Fi init; keep only core active views resident, **lazily build secondary views on entry in `showView()`, and destroy them with `lv_obj_delete_async()` + null pointers on leave**. Also render text outlines via single `lv_label` + `LV_EVENT_DRAW_MAIN_BEGIN` instead of stacked background labels, keep live-view HUD text `>= 16 px`, and use `static lv_grad_dsc_t` with 10%-step `LV_OPA_*` constants.
   - Any app holding active Wi-Fi/TCP/UDP sockets or reconnect tasks MUST register `orb_sys::registerPreSleepCallback()` on `begin()` (and clear it on `destroy()`) to stop tasks and close sockets before `orb_sys` tears down Wi-Fi/netif for Light Sleep.

4. **Keep specifications synchronized**:
   - Whenever layout dimensions, color tokens, text labels, or state transitions change, update the corresponding `docs/apps/<app_name>/UI.md` or `docs/system/DESIGN_SYSTEM.md` in the same task.
