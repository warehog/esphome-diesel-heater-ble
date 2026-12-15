// The MAC text input accepts the formats a user actually types, rejects
// anything that could silently point the link at another device, and an empty
// value clears the binding.
#include <cassert>
#include <string>

#include "../components/diesel_heater_ble/mac_address.h"

using esphome::diesel_heater_ble::format_heater_mac;
using esphome::diesel_heater_ble::parse_heater_mac;

int main() {
  uint64_t mac = 0;
  assert(parse_heater_mac("E0:4E:7A:89:68:D6", mac));
  assert(mac == 0xE04E7A8968D6ULL);
  assert(format_heater_mac(mac) == "E0:4E:7A:89:68:D6");

  // Lower case, dashes and bare hex are all the same address.
  assert(parse_heater_mac("e0-4e-7a-89-68-d6", mac) && mac == 0xE04E7A8968D6ULL);
  assert(parse_heater_mac("e04e7a8968d6", mac) && mac == 0xE04E7A8968D6ULL);

  // Empty clears the binding; it must not look like an address.
  assert(parse_heater_mac("", mac) && mac == 0);
  assert(format_heater_mac(0).empty());

  // A typo is rejected instead of binding to a wrong device.
  assert(!parse_heater_mac("E0:4E:7A:89:68", mac));
  assert(!parse_heater_mac("E0:4E:7A:89:68:D6:11", mac));
  assert(!parse_heater_mac("E0:4E:7A:89:68:DG", mac));
  assert(!parse_heater_mac("E0 4E 7A", mac));
  assert(!parse_heater_mac("  ", mac));  // only separators, no digits
  return 0;
}
