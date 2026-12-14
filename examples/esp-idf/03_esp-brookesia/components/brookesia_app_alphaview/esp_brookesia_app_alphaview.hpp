#pragma once

#include "esp_brookesia.hpp"
#include "ui/alphaview_ui.hpp"

namespace esp_brookesia::apps {

class AlphaViewApp : public systems::phone::App {
public:
    static AlphaViewApp *requestInstance(void);

    AlphaViewApp(const AlphaViewApp &) = delete;
    AlphaViewApp &operator=(const AlphaViewApp &) = delete;

protected:
    AlphaViewApp(void);
    ~AlphaViewApp() override;

    bool init(void) override;
    bool run(void) override;
    bool pause(void) override;
    bool resume(void) override;
    bool back(void) override;
    bool close(void) override;
    bool cleanResource(void) override;

private:
    static void onExitRequested(void *ctx);

    alphaview::AlphaViewUi _ui;
    static AlphaViewApp *_instance;
};

} // namespace esp_brookesia::apps
