#include "esp_brookesia_app_photo_orb.hpp"

#include "esp_lib_utils.h"
#include "storage/photo_store.hpp"

LV_IMG_DECLARE(icon_photo_orb_112_112);

namespace esp_brookesia::apps {

namespace {

constexpr const char *APP_NAME = "PhotoOrb";

systems::base::App::Config makeCoreConfig(void)
{
    return systems::base::App::Config::SIMPLE_CONSTRUCTOR(APP_NAME, &icon_photo_orb_112_112, true);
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

PhotoOrbApp *PhotoOrbApp::_instance = nullptr;

PhotoOrbApp *PhotoOrbApp::requestInstance(void)
{
    if (_instance == nullptr) {
        _instance = new PhotoOrbApp();
    }
    return _instance;
}

PhotoOrbApp::PhotoOrbApp(void)
    : systems::phone::App(makeCoreConfig(), makePhoneConfig())
{
}

PhotoOrbApp::~PhotoOrbApp() = default;

bool PhotoOrbApp::init(void)
{
    photo_orb::PhotoStore::instance().mount();
    return true;
}

bool PhotoOrbApp::run(void)
{
    return _ui.begin(lv_screen_active(), &PhotoOrbApp::onExitRequested, this);
}

bool PhotoOrbApp::pause(void)
{
    _ui.onPause();
    return true;
}

bool PhotoOrbApp::resume(void)
{
    _ui.onResume();
    return true;
}

bool PhotoOrbApp::back(void)
{
    if (_ui.handleBack()) {
        return true;
    }
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool PhotoOrbApp::close(void)
{
    _ui.destroy();
    return true;
}

bool PhotoOrbApp::cleanResource(void)
{
    _ui.destroy();
    return true;
}

void PhotoOrbApp::onExitRequested(void *ctx)
{
    auto *self = static_cast<PhotoOrbApp *>(ctx);
    if (self) {
        self->notifyCoreClosed();
    }
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, PhotoOrbApp, APP_NAME, []() {
    return std::shared_ptr<PhotoOrbApp>(PhotoOrbApp::requestInstance(), [](PhotoOrbApp *) {});
})

} // namespace esp_brookesia::apps
