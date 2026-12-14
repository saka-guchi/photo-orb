#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace alphaview {

/**
 * Discover a Sony camera IP via UPnP/SSDP M-SEARCH (239.255.255.250:1900)
 * targeting urn:schemas-sony-com:service:DigitalImaging:1.
 * Returns true and writes IPv4 string to out_ip if found before timeout or cancel.
 */
bool discoverSonyCameraIp(char *out_ip, size_t out_ip_len, uint32_t timeout_ms,
                          const std::atomic<bool> *cancel_flag = nullptr);

} // namespace alphaview
