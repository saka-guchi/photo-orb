#include "transfer/auth_session.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>
#include "esp_random.h"
#include "esp_timer.h"

namespace photo_orb {

AuthSession::AuthSession(void)
{
    _mutex = xSemaphoreCreateMutex();
}

AuthSession::~AuthSession(void)
{
    if (_mutex) {
        vSemaphoreDelete(_mutex);
        _mutex = nullptr;
    }
}

std::string AuthSession::generateRandomCode(void)
{
    uint8_t byte = 0;
    do {
        esp_fill_random(&byte, 1);
    } while (byte >= 200);
    int val = byte % 100;
    char buf[4] = {};
    std::snprintf(buf, sizeof(buf), "%02d", val);
    return std::string(buf);
}

std::string AuthSession::generateRandomToken(void)
{
    uint8_t raw[16] = {};
    esp_fill_random(raw, sizeof(raw));
    char hex[33] = {};
    for (int i = 0; i < 16; ++i) {
        std::snprintf(hex + i * 2, 3, "%02x", raw[i]);
    }
    return std::string(hex);
}

void AuthSession::resetAndStart(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    std::string c = generateRandomCode();
    std::memcpy(_code, c.c_str(), 3);
    std::memset(_token, 0, sizeof(_token));
    _has_token = false;
    _failed_attempts = 0;
    _locked_until_us = 0;
    _token_expires_us = 0;
    _last_activity_us = esp_timer_get_time();
    xSemaphoreGive(_mutex);
}

void AuthSession::clear(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    std::memset(_code, 0, sizeof(_code));
    std::memset(_token, 0, sizeof(_token));
    _has_token = false;
    _failed_attempts = 0;
    _locked_until_us = 0;
    _token_expires_us = 0;
    _last_activity_us = 0;
    xSemaphoreGive(_mutex);
}

void AuthSession::refreshLockoutLocked(int64_t now_us, bool &out_code_regenerated)
{
    out_code_regenerated = false;
    if (_locked_until_us > 0 && now_us >= _locked_until_us) {
        _locked_until_us = 0;
        _failed_attempts = 0;
        std::string c = generateRandomCode();
        std::memcpy(_code, c.c_str(), 3);
        out_code_regenerated = true;
    }
}

std::string AuthSession::getCode(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    std::string c(_code);
    xSemaphoreGive(_mutex);
    return c;
}

bool AuthSession::isAuthenticated(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    bool ok = _has_token && now < _token_expires_us;
    if (_has_token && now >= _token_expires_us) {
        _has_token = false;
        std::memset(_token, 0, sizeof(_token));
    }
    xSemaphoreGive(_mutex);
    return ok;
}

bool AuthSession::isLocked(int &out_retry_after_sec)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    bool regen = false;
    refreshLockoutLocked(now, regen);
    bool locked = (_locked_until_us > now);
    out_retry_after_sec = locked ? static_cast<int>((_locked_until_us - now + 999999LL) / 1000000LL) : 0;
    xSemaphoreGive(_mutex);
    return locked;
}

AuthVerifyResult AuthSession::verifyCode(const char *code,
                                         std::string &out_token,
                                         int &out_attempts_remaining,
                                         int &out_retry_after_sec)
{
    out_token.clear();
    out_attempts_remaining = 0;
    out_retry_after_sec = 0;

    if (!code || std::strlen(code) != 2 ||
        !std::isdigit(static_cast<unsigned char>(code[0])) ||
        !std::isdigit(static_cast<unsigned char>(code[1]))) {
        return AuthVerifyResult::INVALID_FORMAT;
    }

    xSemaphoreTake(_mutex, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    _last_activity_us = now;

    bool regen = false;
    refreshLockoutLocked(now, regen);

    if (_locked_until_us > now) {
        out_retry_after_sec = static_cast<int>((_locked_until_us - now + 999999LL) / 1000000LL);
        xSemaphoreGive(_mutex);
        return AuthVerifyResult::LOCKED;
    }

    // Constant-time 2-char compare
    uint8_t diff = static_cast<uint8_t>(code[0] ^ _code[0]) | static_cast<uint8_t>(code[1] ^ _code[1]);
    if (diff == 0) {
        _failed_attempts = 0;
        std::string tok = generateRandomToken();
        std::memcpy(_token, tok.c_str(), 33);
        _has_token = true;
        _token_expires_us = now + static_cast<int64_t>(TOKEN_TTL_SEC) * 1000000LL;
        out_token = tok;
        xSemaphoreGive(_mutex);
        return AuthVerifyResult::OK;
    }

    _failed_attempts++;
    if (_failed_attempts >= MAX_FAILS) {
        _locked_until_us = now + static_cast<int64_t>(LOCKOUT_SEC) * 1000000LL;
        out_retry_after_sec = LOCKOUT_SEC;
        xSemaphoreGive(_mutex);
        return AuthVerifyResult::LOCKED;
    }

    out_attempts_remaining = MAX_FAILS - _failed_attempts;
    xSemaphoreGive(_mutex);
    return AuthVerifyResult::INVALID_CODE;
}

bool AuthSession::validateToken(const char *token)
{
    if (!token || std::strlen(token) != 32) {
        return false;
    }
    xSemaphoreTake(_mutex, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    if (!_has_token || now >= _token_expires_us) {
        _has_token = false;
        std::memset(_token, 0, sizeof(_token));
        xSemaphoreGive(_mutex);
        return false;
    }

    uint8_t diff = 0;
    for (int i = 0; i < 32; ++i) {
        diff |= static_cast<uint8_t>(token[i] ^ _token[i]);
    }
    if (diff == 0) {
        _token_expires_us = now + static_cast<int64_t>(TOKEN_TTL_SEC) * 1000000LL;
        _last_activity_us = now;
        xSemaphoreGive(_mutex);
        return true;
    }
    xSemaphoreGive(_mutex);
    return false;
}

void AuthSession::touchActivity(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    _last_activity_us = esp_timer_get_time();
    xSemaphoreGive(_mutex);
}

bool AuthSession::tick(bool &out_inactivity_expired)
{
    out_inactivity_expired = false;
    xSemaphoreTake(_mutex, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    bool regen = false;
    refreshLockoutLocked(now, regen);
    if (_last_activity_us > 0 && (now - _last_activity_us) >= static_cast<int64_t>(INACTIVITY_SEC) * 1000000LL) {
        out_inactivity_expired = true;
    }
    xSemaphoreGive(_mutex);
    return regen;
}

} // namespace photo_orb
