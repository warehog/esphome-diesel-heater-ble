#include "protocol_baab.h"

#include <cmath>

namespace esphome {
namespace diesel_heater_ble {
namespace {

// Request layout: BA AB 04 BB <sub> 00 00 <sum>, where sum is the low byte of
// the sum of the first seven bytes (AirHeaterCC utils/index.ts calculatedSum).
CommandFrame baab_frame_(uint8_t cmd, uint8_t a, uint8_t b, uint8_t c) {
  CommandFrame frame{0xBA, 0xAB, 0x04, cmd, a, b, c, 0};
  uint8_t sum = 0;
  for (std::size_t i = 0; i < 7; ++i) sum = static_cast<uint8_t>(sum + frame[i]);
  frame[7] = sum;
  return frame;
}

// Control sub-codes of command 0xBB as used by AirHeaterCC pages/index.
constexpr uint8_t kCmdControl = 0xBB;
constexpr uint8_t kSubHeatOn = 0xA1;      // "加热": start heating
constexpr uint8_t kSubLevelUp = 0xA2;     // "add"
constexpr uint8_t kSubLevelDown = 0xA3;   // "reduce"
constexpr uint8_t kSubBlow = 0xA4;        // "吹风": ventilation
constexpr uint8_t kSubHighAltitude = 0xA5;
constexpr uint8_t kSubAuto = 0xA6;        // openOnAuto (auto start/stop)
constexpr uint8_t kSubModeManual = 0xAC;  // sent by switchMode when in thermostat
constexpr uint8_t kSubModeThermostat = 0xAD;  // sent by switchMode when in manual

// Heat is a TOGGLE: one A1 frame starts heating and, sent while heating, begins
// the controlled cooldown. There is no separate off code (A0 does nothing).
constexpr uint8_t kCmdStatus = 0xCC;
constexpr uint8_t kCmdSetTemperature = 0xDB;
constexpr uint8_t kCmdConfigQuery = 0xDC;
constexpr uint8_t kCmdOffsets = 0xDA;
constexpr uint8_t kSubUnitCelsius = 0xA7;
constexpr uint8_t kSubUnitFahrenheit = 0xA8;
constexpr uint8_t kSubUnitMetres = 0xA9;
constexpr uint8_t kSubUnitFeet = 0xAA;

}  // namespace

bool BaabProtocolDriver::looks_like_baab(const std::vector<uint8_t> &raw) {
  return raw.size() >= 2 && raw[0] == 0xAB && raw[1] == 0xBA;
}

ParseResult BaabProtocolDriver::parse(const std::vector<uint8_t> &raw, HeaterState &state) const {
  if (raw.size() < 2) return ParseResult::INCOMPLETE;
  if (raw[0] != 0xAB || raw[1] != 0xBA) return ParseResult::UNKNOWN_PROTOCOL;
  // Status response layout (0xAB 0xBA 0x11 0xCC then 14 bytes) as read by
  // AirHeaterCC store/index.ts handData(): indices 4..17 after the header.
  // AB BA 04 DC <startup> <shutdown> <unit>: the thermostat hysteresis
  // configuration, answered as its own message. Merge it onto the current
  // state so the status fields survive.
  if (raw.size() >= 4 && raw[3] == kCmdConfigQuery) {
    if (raw.size() < 7) return ParseResult::INCOMPLETE;
    HeaterState parsed = state;
    parsed.valid = true;
    parsed.variant = ProtocolVariant::BAAB_ABBA;
    parsed.acknowledged_command = {raw[3], true};
    parsed.startup_offset = {raw[4], true};
    parsed.shutdown_offset = {raw[5], true};
    state = parsed;
    return ParseResult::OK;
  }
  if (raw.size() < 18) return ParseResult::INCOMPLETE;
  if (raw[3] != kCmdStatus) return ParseResult::UNSUPPORTED_MESSAGE;

  HeaterState parsed{};
  parsed.valid = true;
  parsed.variant = ProtocolVariant::BAAB_ABBA;
  parsed.acknowledged_command = {raw[3], true};
  // The status frame does not carry the hysteresis offsets; keep the last
  // values received in the DC configuration reply.
  parsed.startup_offset = state.startup_offset;
  parsed.shutdown_offset = state.shutdown_offset;

  const uint8_t status = raw[4];
  const uint8_t mode = raw[5];
  const bool fault = mode == 0xFF;
  // Status codes: 00 off, 01 heating, 02 cooling down, 04 ventilation, 06 pause.
  // Only heating and ventilation count as "on": 02 and 06 are the tail of a
  // stop (or the idle between thermostat cycles) and the controller can sit
  // in them for minutes, so a switch waiting for 00 would look stuck on.
  parsed.raw_running_state = {status, true};
  parsed.power = {status == 0x01 || status == 0x04, true};
  parsed.raw_running_step = {status, true};
  parsed.legacy_ui_heating = {status == 0x01, true};
  parsed.error_code = {static_cast<uint8_t>(fault ? raw[6] : 0), true};
  if (!fault) {
    // App mode codes: 0x00 manual, 0x01 thermostat. Map onto the normalized
    // 1/2 raw codes so the existing running-mode sensor keeps its meaning.
    const uint8_t mapped_mode = mode == 0x00 ? 1 : (mode == 0x01 ? 2 : 0);
    parsed.raw_operating_mode = {mapped_mode, true};
    const OperatingMode operating_mode = operating_mode_from_raw(mapped_mode);
    if (is_normalized_operating_mode(operating_mode)) parsed.operating_mode = {operating_mode, true};
  }
  parsed.automatic_heating_enabled = {raw[8] == 0x01, true};
  parsed.supply_voltage_v = {static_cast<float>(raw[9]), true};
  const bool fahrenheit = raw[10] != 0x00;
  parsed.reported_temperature_unit = {fahrenheit ? TemperatureUnit::FAHRENHEIT : TemperatureUnit::CELSIUS, true};
  // Ambient byte: the app subtracts 30 (Celsius) or 22 (Fahrenheit).
  const float ambient_c = fahrenheit
                              ? (static_cast<float>(raw[11]) - 22.0f - 32.0f) * 5.0f / 9.0f
                              : static_cast<float>(raw[11]) - 30.0f;
  parsed.cabin_temperature_c = {ambient_c, true};
  // Byte 6 is the set value: the manual gear in manual mode and the target
  // temperature (in the reported unit) in thermostat mode. The app labels it
  // "gear" everywhere, but a frame with mode=01 and 0x16 (22) only reads as
  // the target temperature.
  const uint8_t set_value = raw[6];
  if (!fault) {
    if (mode == 0x00) {
      if (set_value >= 1 && set_value <= 10) parsed.manual_level = {set_value, true};
    } else if (mode == 0x01) {
      const float target_c = fahrenheit ? (static_cast<float>(set_value) - 32.0f) * 5.0f / 9.0f
                                        : static_cast<float>(set_value);
      parsed.target_temperature_c = {target_c, true};
    }
  }
  parsed.case_temperature_c = {static_cast<float>((raw[12] << 8) | raw[13]), true};
  const bool imperial = raw[14] != 0x00;
  parsed.reported_altitude_unit = {imperial ? AltitudeUnit::IMPERIAL : AltitudeUnit::METRES, true};
  parsed.high_altitude_enabled = {raw[15] == 0x01, true};
  const float altitude = static_cast<float>((raw[16] << 8) | raw[17]);
  parsed.altitude_m = {imperial ? altitude * 0.3048f : altitude, true};

  state = parsed;
  return ParseResult::OK;
}

CommandBatch BaabProtocolDriver::status(uint16_t passkey) const {
  (void) passkey;
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdStatus, 0x00, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::clock(uint16_t passkey, uint16_t minutes_since_midnight) const {
  (void) passkey;
  (void) minutes_since_midnight;
  return CommandBatch::with_result(CommandResult::UNSUPPORTED);
}

CommandBatch BaabProtocolDriver::power(const HeaterState &state, uint16_t passkey, bool enabled) const {
  (void) passkey;
  if (!state.valid || !state.power.valid) return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (state.power.value == enabled) return CommandBatch::with_result(CommandResult::NO_CHANGE);
  // A1 is a toggle: the same frame starts heating and stops it. The state we
  // read decides the direction, so no separate "off" code exists or is needed.
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdControl, kSubHeatOn, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::manual_level(const HeaterState &state, uint16_t passkey, uint8_t level) const {
  (void) passkey;
  if (level < 1 || level > 10) return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  if (!state.valid || !state.manual_level.valid) return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  if (state.operating_mode.valid && state.operating_mode.value != OperatingMode::MANUAL_LEVEL) {
    batch.append(baab_frame_(kCmdControl, kSubModeManual, 0x00, 0x00));
  }
  // The app only offers gear +/- steps; one frame per call steps by one.
  if (level > state.manual_level.value) {
    batch.append(baab_frame_(kCmdControl, kSubLevelUp, 0x00, 0x00));
  } else if (level < state.manual_level.value) {
    batch.append(baab_frame_(kCmdControl, kSubLevelDown, 0x00, 0x00));
  }
  return batch.empty() ? CommandBatch::with_result(CommandResult::NO_CHANGE) : batch;
}

CommandBatch BaabProtocolDriver::temperature_c(const HeaterState &state, uint16_t passkey, float temperature_c) const {
  (void) passkey;
  // The FDik U7 accepts thermostat setpoints from 5 C (observed on the
  // device), unlike the AA family's 8 C floor.
  if (!std::isfinite(temperature_c) || temperature_c < this->min_target_temperature_c() ||
      temperature_c > this->max_target_temperature_c())
    return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  const bool fahrenheit = state.reported_temperature_unit.valid &&
                          state.reported_temperature_unit.value == TemperatureUnit::FAHRENHEIT;
  int wire = static_cast<int>(std::lround(temperature_c));
  if (fahrenheit) wire = static_cast<int>(std::lround(temperature_c * 9.0f / 5.0f + 32.0f));
  if (wire < 0 || wire > 255) return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  if (state.operating_mode.valid && state.operating_mode.value != OperatingMode::THERMOSTAT) {
    batch.append(baab_frame_(kCmdControl, kSubModeThermostat, 0x00, 0x00));
  }
  batch.append(baab_frame_(kCmdSetTemperature, static_cast<uint8_t>(wire), 0x00, fahrenheit ? 0x01 : 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::temperature_offset_c(const HeaterState &state, uint16_t passkey,
                                                      float temperature_offset_c) const {
  (void) state;
  (void) passkey;
  (void) temperature_offset_c;
  return CommandBatch::with_result(CommandResult::UNSUPPORTED);
}

CommandBatch BaabProtocolDriver::automatic_heating(const HeaterState &state, uint16_t passkey, bool enabled) const {
  (void) passkey;
  if (!state.valid || !state.automatic_heating_enabled.valid)
    return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (state.automatic_heating_enabled.value == enabled) return CommandBatch::with_result(CommandResult::NO_CHANGE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdControl, kSubAuto, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::config_query() const {
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdConfigQuery, 0x00, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::ventilation(const HeaterState &state, uint16_t passkey) const {
  (void) passkey;
  if (!state.valid || !state.raw_running_state.valid) return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (state.raw_running_state.value == 0x04) return CommandBatch::with_result(CommandResult::NO_CHANGE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdControl, kSubBlow, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::high_altitude(const HeaterState &state, uint16_t passkey, bool enabled) const {
  (void) passkey;
  if (!state.valid || !state.high_altitude_enabled.valid)
    return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (state.high_altitude_enabled.value == enabled) return CommandBatch::with_result(CommandResult::NO_CHANGE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdControl, kSubHighAltitude, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::temperature_unit(const HeaterState &state, uint16_t passkey, TemperatureUnit unit) const {
  (void) passkey;
  if (!state.valid || !state.reported_temperature_unit.valid)
    return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (state.reported_temperature_unit.value == unit) return CommandBatch::with_result(CommandResult::NO_CHANGE);
  if (unit != TemperatureUnit::CELSIUS && unit != TemperatureUnit::FAHRENHEIT)
    return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdControl, unit == TemperatureUnit::CELSIUS ? kSubUnitCelsius : kSubUnitFahrenheit, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::altitude_unit(const HeaterState &state, uint16_t passkey, AltitudeUnit unit) const {
  (void) passkey;
  if (!state.valid || !state.reported_altitude_unit.valid)
    return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (state.reported_altitude_unit.value == unit) return CommandBatch::with_result(CommandResult::NO_CHANGE);
  if (unit != AltitudeUnit::METRES && unit != AltitudeUnit::IMPERIAL)
    return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdControl, unit == AltitudeUnit::METRES ? kSubUnitMetres : kSubUnitFeet, 0x00, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::startup_offset(const HeaterState &state, uint16_t passkey, uint8_t offset) const {
  (void) passkey;
  if (!state.valid || !state.shutdown_offset.valid) return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (offset > 30) return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  if (state.startup_offset.valid && state.startup_offset.value == offset)
    return CommandBatch::with_result(CommandResult::NO_CHANGE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdOffsets, offset, state.shutdown_offset.value, 0x00));
  return batch;
}

CommandBatch BaabProtocolDriver::shutdown_offset(const HeaterState &state, uint16_t passkey, uint8_t offset) const {
  (void) passkey;
  if (!state.valid || !state.startup_offset.valid) return CommandBatch::with_result(CommandResult::STATE_UNAVAILABLE);
  if (offset > 30) return CommandBatch::with_result(CommandResult::INVALID_VALUE);
  if (state.shutdown_offset.valid && state.shutdown_offset.value == offset)
    return CommandBatch::with_result(CommandResult::NO_CHANGE);
  CommandBatch batch = CommandBatch::with_result(CommandResult::READY);
  batch.append(baab_frame_(kCmdOffsets, state.startup_offset.value, offset, 0x00));
  return batch;
}

}  // namespace diesel_heater_ble
}  // namespace esphome
