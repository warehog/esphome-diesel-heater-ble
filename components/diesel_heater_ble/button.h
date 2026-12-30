#pragma once

#if defined(USE_ESP32) && defined(USE_BUTTON)

#include "esphome/components/button/button.h"
#include "esphome/core/log.h"
#include "heater.h"

namespace esphome {
namespace diesel_heater_ble {

class LevelUpButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  LevelUpButton() = default;

 protected:
  void press_action() override { this->parent_->on_level_up_button_press(); }
};

class LevelDownButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  LevelDownButton() = default;

 protected:
  void press_action() override { this->parent_->on_level_down_button_press(); }
};

class TempUpButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  TempUpButton() = default;

 protected:
  void press_action() override { this->parent_->on_temp_up_button_press(); }
};

class TempDownButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  TempDownButton() = default;

 protected:
  void press_action() override { this->parent_->on_temp_down_button_press(); }
};

class VentilationButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  VentilationButton() = default;

 protected:
  void press_action() override { this->parent_->on_ventilation_button_press(); }
};

class TempUnitCButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  TempUnitCButton() = default;

 protected:
  void press_action() override { this->parent_->on_temp_unit_c_button_press(); }
};

class TempUnitFButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  TempUnitFButton() = default;

 protected:
  void press_action() override { this->parent_->on_temp_unit_f_button_press(); }
};

class AltitudeUnitMButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  AltitudeUnitMButton() = default;

 protected:
  void press_action() override { this->parent_->on_altitude_unit_m_button_press(); }
};

class AltitudeUnitFtButton : public button::Button, public Parented<DieselHeaterBLE> {
 public:
  AltitudeUnitFtButton() = default;

 protected:
  void press_action() override { this->parent_->on_altitude_unit_ft_button_press(); }
};

}  // namespace diesel_heater_ble
}  // namespace esphome

#endif  // USE_ESP32 && USE_BUTTON
