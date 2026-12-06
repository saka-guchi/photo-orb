#pragma once

#include "systems/phone/esp_brookesia_phone_app.hpp"
#include "ui/photo_ui.hpp"

namespace esp_brookesia::apps {

class PhotoApp : public systems::phone::App {
public:
    static PhotoApp *requestInstance(void);
    ~PhotoApp() override;

protected:
    PhotoApp(void);

    bool init(void) override;
    bool run(void) override;
    bool pause(void) override;
    bool resume(void) override;
    bool back(void) override;
    bool close(void) override;
    bool cleanResource(void) override;

private:
    static void onExitRequested(void *ctx);
    static PhotoApp *_instance;

    photo_app::PhotoUi _ui;
};

} // namespace esp_brookesia::apps
