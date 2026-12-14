#include "esp_brookesia_app_alphaview.hpp"

#include "esp_lib_utils.h"

LV_IMG_DECLARE(icon_alphaview_112_112);

namespace esp_brookesia::apps {

namespace {

constexpr const char *APP_NAME = "AlphaView";

systems::base::App::Config makeCoreConfig(void)
{
    return systems::base::App::Config::SIMPLE_CONSTRUCTOR(APP_NAME, &icon_alphaview_112_112, true);
}

systems::phone::App::Config makePhoneConfig(void)
{
    systems::phone::App::Config cfg = systems::phone::App::Config::SIMPLE_CONSTRUCTOR(nullptr, false, false);
    cfg.app_launcher_page_index = 0;
    cfg.status_bar_visual_mode = systems::phone::StatusBar::VisualMode::HIDE;
    cfg.navigation_bar_visual_mode = systems::phone::NavigationBar::VisualMode::HIDE;
    cfg.flags.enable_navigation_gesture = 0;
    return cfg;
}

} // namespace

AlphaViewApp *AlphaViewApp::_instance = nullptr;

AlphaViewApp *AlphaViewApp::requestInstance(void)
{
    if (_instance == nullptr) {
        _instance = new AlphaViewApp();
    }
    return _instance;
}

AlphaViewApp::AlphaViewApp(void)
    : systems::phone::App(makeCoreConfig(), makePhoneConfig())
{
}

AlphaViewApp::~AlphaViewApp() = default;

bool AlphaViewApp::init(void)
{
    return true;
}

bool AlphaViewApp::run(void)
{
    return _ui.begin(lv_screen_active(), &AlphaViewApp::onExitRequested, this);
}

bool AlphaViewApp::pause(void)
{
    _ui.onPause();
    return true;
}

bool AlphaViewApp::resume(void)
{
    _ui.onResume();
    return true;
}

bool AlphaViewApp::back(void)
{
    if (_ui.handleBack()) {
        return true;
    }
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool AlphaViewApp::close(void)
{
    _ui.destroy();
    return true;
}

bool AlphaViewApp::cleanResource(void)
{
    _ui.destroy();
    return true;
}

void AlphaViewApp::onExitRequested(void *ctx)
{
    auto *self = static_cast<AlphaViewApp *>(ctx);
    if (self) {
        self->notifyCoreClosed();
    }
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, AlphaViewApp, APP_NAME, []() {
    return std::shared_ptr<AlphaViewApp>(AlphaViewApp::requestInstance(), [](AlphaViewApp *) {});
})

} // namespace esp_brookesia::apps
