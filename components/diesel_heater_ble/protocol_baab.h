#pragma once

#include "protocol.h"

namespace esphome {
namespace diesel_heater_ble {

// AirHeaterCC family (EC BLE module): requests are `BA AB 04 <cmd> ...` with a
// trailing sum-of-bytes checksum, responses come back as `AB BA <len> <cmd>`.
// Eight-byte command frames fit the shared CommandFrame; the set-time frame
// (0xEA) is nine bytes and is therefore not offered.
class BaabProtocolDriver : public ProtocolDriver {
 public:
  ProtocolVariant variant() const override { return ProtocolVariant::BAAB_ABBA; }
  Capabilities capabilities() const override { return capabilities_for(ProtocolVariant::BAAB_ABBA); }
  ParseResult parse(const std::vector<uint8_t> &raw, HeaterState &state) const override;

  CommandBatch status(uint16_t passkey) const override;
  CommandBatch clock(uint16_t passkey, uint16_t minutes_since_midnight) const override;
  CommandBatch power(const HeaterState &state, uint16_t passkey, bool enabled) const override;
  CommandBatch manual_level(const HeaterState &state, uint16_t passkey, uint8_t level) const override;
  CommandBatch temperature_c(const HeaterState &state, uint16_t passkey, float temperature_c) const override;
  CommandBatch temperature_offset_c(const HeaterState &state, uint16_t passkey, float temperature_offset_c) const override;
  CommandBatch automatic_heating(const HeaterState &state, uint16_t passkey, bool enabled) const override;
  CommandBatch config_query() const override;
  CommandBatch ventilation(const HeaterState &state, uint16_t passkey) const override;
  CommandBatch high_altitude(const HeaterState &state, uint16_t passkey, bool enabled) const override;
  CommandBatch temperature_unit(const HeaterState &state, uint16_t passkey, TemperatureUnit unit) const override;
  CommandBatch altitude_unit(const HeaterState &state, uint16_t passkey, AltitudeUnit unit) const override;
  CommandBatch startup_offset(const HeaterState &state, uint16_t passkey, uint8_t offset) const override;
  CommandBatch shutdown_offset(const HeaterState &state, uint16_t passkey, uint8_t offset) const override;
  // The FDik U7 thermostat accepts setpoints from 5 C (observed on the device);
  // the upper bound stays the shared 36 C until the controller proves higher.
  float min_target_temperature_c() const override { return 5.0f; }
  float max_target_temperature_c() const override { return 36.0f; }
  bool echoes_command() const override { return false; }

  static bool looks_like_baab(const std::vector<uint8_t> &raw);
};

}  // namespace diesel_heater_ble
}  // namespace esphome
