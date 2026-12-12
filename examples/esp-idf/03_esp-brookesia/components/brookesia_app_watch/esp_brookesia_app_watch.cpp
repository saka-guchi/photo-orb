#include "esp_brookesia_app_watch.hpp"

#include "esp_lib_utils.h"
#include "watch_assets_layout.h"

namespace esp_brookesia::apps {

namespace {

constexpr const char *APP_NAME = "Watch";

systems::base::App::Config makeCoreConfig(void)
{
    return systems::base::App::Config::SIMPLE_CONSTRUCTOR(APP_NAME, &icon_watch_112_112, true);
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

WatchApp *WatchApp::_instance = nullptr;

WatchApp *WatchApp::requestInstance(void)
{
    if (_instance == nullptr) {
        _instance = new WatchApp();
    }
    return _instance;
}

WatchApp::WatchApp(void)
    : systems::phone::App(makeCoreConfig(), makePhoneConfig())
{
}

WatchApp::~WatchApp() = default;

bool WatchApp::init(void)
{
    return true;
}

bool WatchApp::run(void)
{
    return _ui.begin(lv_screen_active(), &WatchApp::onExitRequested, this);
}

bool WatchApp::pause(void)
{
    _ui.onPause();
    return true;
}

bool WatchApp::resume(void)
{
    _ui.onResume();
    return true;
}

bool WatchApp::back(void)
{
    if (_ui.handleBack()) {
        return true;
    }
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool WatchApp::close(void)
{
    _ui.destroy();
    return true;
}

bool WatchApp::cleanResource(void)
{
    _ui.destroy();
    return true;
}

void WatchApp::onExitRequested(void *ctx)
{
    auto *self = static_cast<WatchApp *>(ctx);
    if (self) {
        self->notifyCoreClosed();
    }
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, WatchApp, APP_NAME, []() {
    return std::shared_ptr<WatchApp>(WatchApp::requestInstance(), [](WatchApp *) {});
})

} // namespace esp_brookesia::apps
