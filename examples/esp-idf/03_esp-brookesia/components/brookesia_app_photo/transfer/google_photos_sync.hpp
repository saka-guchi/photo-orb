#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace photo_app {

enum class SyncState : uint8_t {
    IDLE = 0,
    CONNECTING_WIFI,
    FETCHING_ALBUM,
    DOWNLOADING,
    DONE,
    ERROR,
    CANCELLED,
};

struct SyncProgress {
    SyncState state = SyncState::IDLE;
    uint32_t current = 0;
    uint32_t total = 0;
    uint32_t added = 0;
    uint32_t skipped = 0;
    uint32_t failed = 0;
    std::string error_code;   // e.g. "no_wifi", "no_url", "wifi_fail", "fetch_fail", "no_photos"
    std::string detail;       // extra technical detail
    std::string last_saved_id;
};

class GooglePhotosSync {
public:
    GooglePhotosSync(void);
    ~GooglePhotosSync(void);

    GooglePhotosSync(const GooglePhotosSync &) = delete;
    GooglePhotosSync &operator=(const GooglePhotosSync &) = delete;

    bool start(void);
    void requestCancel(void);
    void waitStopped(uint32_t max_wait_ms = 5000);
    bool isRunning(void) const { return _running.load(); }

    SyncProgress getProgress(void);

private:
    static void syncTask(void *arg);
    void runSync(void);
    void updateProgress(const SyncProgress &p);

    SemaphoreHandle_t _mutex = nullptr;
    TaskHandle_t _task = nullptr;
    std::atomic<bool> _running{false};
    std::atomic<bool> _cancel_req{false};
    SyncProgress _progress;
};

} // namespace photo_app
