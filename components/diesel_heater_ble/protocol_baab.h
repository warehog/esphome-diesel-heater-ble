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

  static bool looks_like_baab(const std::vector<uint8_t> &raw);
};

}  // namespace diesel_heater_ble
}  // namespace esphome
