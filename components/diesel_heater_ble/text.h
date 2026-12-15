#pragma once

#ifdef USE_ESP32

#include "esphome/components/text/text.h"
#include "heater.h"

namespace esphome {
namespace diesel_heater_ble {

// Text input carrying the controller's BLE address. Typing a new MAC stores it
// in NVS and rebinds the BLE client at runtime, so a device whose MAC is only
// known after installation never needs a reflash.
class DieselHeaterMacText : public text::Text, public Parented<DieselHeaterBLE> {
 public:
  DieselHeaterMacText() = default;

 protected:
  void control(const std::string &value) override { this->parent_->on_mac_text(value); }
};

}  // namespace diesel_heater_ble
}  // namespace esphome

#endif
