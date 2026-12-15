#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace esphome {
namespace diesel_heater_ble {

// The controller's BLE address, typed by the user once the heater is at hand.
// Accepts "AA:BB:CC:DD:EE:FF", "AA-BB-CC-DD-EE-FF" and "AABBCCDDEEFF" in any
// case; an empty string clears the binding (the link stays off). Anything else
// is rejected, because a typo must not silently point the link at a different
// device on the bus.
inline bool parse_heater_mac(const std::string &text, uint64_t &out) {
  // Only a really empty field clears the binding; separators without digits
  // ("  ", "::") are a typo, not a request to unbind.
  if (text.empty()) {
    out = 0;
    return true;
  }
  uint64_t mac = 0;
  size_t digits = 0;
  for (const char c : text) {
    if (c == ':' || c == '-' || c == ' ') continue;
    uint8_t nibble;
    if (c >= '0' && c <= '9') {
      nibble = static_cast<uint8_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      nibble = static_cast<uint8_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      nibble = static_cast<uint8_t>(c - 'A' + 10);
    } else {
      return false;
    }
    if (digits >= 12) return false;
    mac = (mac << 4) | nibble;
    ++digits;
  }
  if (digits != 12) return false;
  out = mac;
  return true;
}

inline std::string format_heater_mac(uint64_t mac) {
  if (mac == 0) return "";
  char buffer[18];
  std::snprintf(buffer, sizeof(buffer), "%02X:%02X:%02X:%02X:%02X:%02X", static_cast<unsigned>((mac >> 40) & 0xFF),
                static_cast<unsigned>((mac >> 32) & 0xFF), static_cast<unsigned>((mac >> 24) & 0xFF),
                static_cast<unsigned>((mac >> 16) & 0xFF), static_cast<unsigned>((mac >> 8) & 0xFF),
                static_cast<unsigned>(mac & 0xFF));
  return std::string(buffer);
}

}  // namespace diesel_heater_ble
}  // namespace esphome
