#pragma once

#include "esp_brookesia.hpp"
#include "ui/watch_ui.hpp"

namespace esp_brookesia::apps {

class WatchApp : public systems::phone::App {
public:
    static WatchApp *requestInstance(void);
    ~WatchApp() override;

protected:
    bool init(void) override;
    bool run(void) override;
    bool pause(void) override;
    bool resume(void) override;
    bool back(void) override;
    bool close(void) override;
    bool cleanResource(void) override;

private:
    WatchApp(void);
    static void onExitRequested(void *ctx);

    static WatchApp *_instance;
    watch_app::WatchUi _ui;
};

} // namespace esp_brookesia::apps
