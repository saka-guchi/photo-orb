#pragma once

#include <stdint.h>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace photo_orb {

enum class AuthVerifyResult {
    OK,
    INVALID_FORMAT,
    INVALID_CODE,
    LOCKED,
};

class AuthSession {
public:
    static constexpr int MAX_FAILS = 5;
    static constexpr int LOCKOUT_SEC = 30;
    static constexpr int TOKEN_TTL_SEC = 600;
    static constexpr int INACTIVITY_SEC = 600;

    AuthSession(void);
    ~AuthSession(void);

    void resetAndStart(void);
    void clear(void);

    std::string getCode(void);
    bool isAuthenticated(void);
    bool isLocked(int &out_retry_after_sec);

    AuthVerifyResult verifyCode(const char *code,
                                std::string &out_token,
                                int &out_attempts_remaining,
                                int &out_retry_after_sec);

    bool validateToken(const char *token);
    void touchActivity(void);

    // Returns true if state changed (e.g. lockout expired -> new code generated)
    bool tick(bool &out_inactivity_expired);

private:
    std::string generateRandomCode(void);
    std::string generateRandomToken(void);
    void refreshLockoutLocked(int64_t now_us, bool &out_code_regenerated);

    SemaphoreHandle_t _mutex = nullptr;
    char _code[3] = {'0', '0', '\0'};
    char _token[33] = {};
    bool _has_token = false;
    int _failed_attempts = 0;
    int64_t _locked_until_us = 0;
    int64_t _token_expires_us = 0;
    int64_t _last_activity_us = 0;
};

} // namespace photo_orb
