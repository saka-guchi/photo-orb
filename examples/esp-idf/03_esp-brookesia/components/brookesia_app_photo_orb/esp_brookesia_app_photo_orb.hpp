#pragma once

#include "systems/phone/esp_brookesia_phone_app.hpp"
#include "ui/photo_orb_ui.hpp"

namespace esp_brookesia::apps {

class PhotoOrbApp : public systems::phone::App {
public:
    static PhotoOrbApp *requestInstance(void);
    ~PhotoOrbApp() override;

protected:
    PhotoOrbApp(void);

    bool init(void) override;
    bool run(void) override;
    bool pause(void) override;
    bool resume(void) override;
    bool back(void) override;
    bool close(void) override;
    bool cleanResource(void) override;

private:
    static void onExitRequested(void *ctx);
    static PhotoOrbApp *_instance;

    photo_orb::PhotoOrbUi _ui;
};

} // namespace esp_brookesia::apps
