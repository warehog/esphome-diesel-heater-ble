#pragma once

#if defined(USE_ESP32) && defined(USE_SWITCH)

#include "esphome/components/switch/switch.h"
#include "esphome/core/log.h"
#include "heater.h"

namespace esphome {
namespace diesel_heater_ble {

class PowerSwitch : public switch_::Switch, public Parented<DieselHeaterBLE> {
 public:
  PowerSwitch() = default;

 protected:
  void write_state(bool state) override { this->parent_->on_power_switch(state); }
};

// Constant-temperature start/stop (the controller's own "full automatic").
// Turning it off leaves the thermostat/manual mode untouched.
class AutomaticHeatingSwitch : public switch_::Switch, public Parented<DieselHeaterBLE> {
 public:
  AutomaticHeatingSwitch() = default;

 protected:
  void write_state(bool state) override { this->parent_->on_automatic_heating_switch(state); }
};

// HeaterCC high-altitude mode (command A5, status byte 15).
class HighAltitudeSwitch : public switch_::Switch, public Parented<DieselHeaterBLE> {
 public:
  HighAltitudeSwitch() = default;

 protected:
  void write_state(bool state) override { this->parent_->on_high_altitude_switch(state); }
};

// Local gate for the ESP's BLE link: switching it off disconnects the client
// and keeps it disabled, so the heater can be taken over by the phone app.
class BluetoothSwitch : public switch_::Switch, public Parented<DieselHeaterBLE> {
 public:
  BluetoothSwitch() = default;

 protected:
  void write_state(bool state) override { this->parent_->on_bluetooth_switch(state); }
};

}  // namespace diesel_heater_ble
}  // namespace esphome

#endif  // USE_ESP32 && USE_SWITCH
