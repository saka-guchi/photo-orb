#include "esp_brookesia_app_photo.hpp"

#include "esp_lib_utils.h"
#include "storage/photo_store.hpp"

LV_IMG_DECLARE(icon_photo_112_112);

namespace esp_brookesia::apps {

namespace {

constexpr const char *APP_NAME = "Photo";

systems::base::App::Config makeCoreConfig(void)
{
    return systems::base::App::Config::SIMPLE_CONSTRUCTOR(APP_NAME, &icon_photo_112_112, true);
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

PhotoApp *PhotoApp::_instance = nullptr;

PhotoApp *PhotoApp::requestInstance(void)
{
    if (_instance == nullptr) {
        _instance = new PhotoApp();
    }
    return _instance;
}

PhotoApp::PhotoApp(void)
    : systems::phone::App(makeCoreConfig(), makePhoneConfig())
{
}

PhotoApp::~PhotoApp() = default;

bool PhotoApp::init(void)
{
    photo_app::PhotoStore::instance().mount();
    return true;
}

bool PhotoApp::run(void)
{
    return _ui.begin(lv_screen_active(), &PhotoApp::onExitRequested, this);
}

bool PhotoApp::pause(void)
{
    _ui.onPause();
    return true;
}

bool PhotoApp::resume(void)
{
    _ui.onResume();
    return true;
}

bool PhotoApp::back(void)
{
    if (_ui.handleBack()) {
        return true;
    }
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool PhotoApp::close(void)
{
    _ui.destroy();
    return true;
}

bool PhotoApp::cleanResource(void)
{
    _ui.destroy();
    return true;
}

void PhotoApp::onExitRequested(void *ctx)
{
    auto *self = static_cast<PhotoApp *>(ctx);
    if (self) {
        self->notifyCoreClosed();
    }
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, PhotoApp, APP_NAME, []() {
    return std::shared_ptr<PhotoApp>(PhotoApp::requestInstance(), [](PhotoApp *) {});
})

} // namespace esp_brookesia::apps
