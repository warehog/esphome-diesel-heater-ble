// AirHeaterCC (BAAB) family: request layout, status response interpretation
// and the two direction-sensitive mode codes (AC manual, AD thermostat).
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../components/diesel_heater_ble/protocol_baab.h"

using namespace esphome::diesel_heater_ble;

static std::vector<uint8_t> hex(const char *text) {
  std::vector<uint8_t> out;
  for (size_t i = 0; text[i] != '\0' && text[i + 1] != '\0'; i += 2) {
    char byte[3] = {text[i], text[i + 1], 0};
    out.push_back(static_cast<uint8_t>(strtoul(byte, nullptr, 16)));
  }
  return out;
}

int main() {
  BaabProtocolDriver driver;
  assert(driver.variant() == ProtocolVariant::BAAB_ABBA);

  // Status request equals the byte string the app writes on connect.
  {
    const CommandBatch batch = driver.status(0);
    assert(batch.sendable());
    const CommandFrame *frame = batch.frame_at(0);
    const uint8_t expected[8] = {0xBA, 0xAB, 0x04, 0xCC, 0x00, 0x00, 0x00, 0x35};
    assert(std::memcmp(frame->data(), expected, 8) == 0);
  }

  // Status response: AB BA 11 CC | status(0=off,1=heat,4=blow) | mode(0=manual,1=thermostat) | gear |
  // ? | isAuto | volts | unit | ambient-30 | case_hi | case_lo | alt_unit | alt_mode | alt_hi | alt_lo
  {
    HeaterState state{};
    const auto frame = hex("abba11cc"  // header + status command
                           "01"        // status: heating
                           "00"        // mode: manual
                           "05"        // gear 5
                           "00"
                           "01"        // automatic start/stop on
                           "14"        // 20 V
                           "00"        // celsius
                           "30"        // ambient = 48 - 30 = 18 C
                           "00c8"      // case = 200
                           "00"        // metres
                           "00"        // altitude mode
                           "0032");    // altitude = 50 m
    const ParseResult result = driver.parse(frame, state);
    assert(result == ParseResult::OK);
    assert(state.variant == ProtocolVariant::BAAB_ABBA);
    assert(state.power.valid && state.power.value);
    assert(state.operating_mode.valid && state.operating_mode.value == OperatingMode::MANUAL_LEVEL);
    assert(state.raw_operating_mode.valid && state.raw_operating_mode.value == 1);
    assert(state.manual_level.valid && state.manual_level.value == 5);
    assert(!state.target_temperature_c.valid);

    // Thermostat mode: the same byte carries the target temperature.
    HeaterState thermostat{};
    const auto thermostat_frame = hex("abba11cc" "02" "01" "16" "03" "01" "0c" "00" "36" "001a" "00" "00" "0000" "0000" "bb");
    assert(driver.parse(thermostat_frame, thermostat) == ParseResult::OK);
    assert(thermostat.operating_mode.valid && thermostat.operating_mode.value == OperatingMode::THERMOSTAT);
    assert(thermostat.target_temperature_c.valid && thermostat.target_temperature_c.value == 22.0f);
    assert(!thermostat.manual_level.valid);
    // Cooling (02) and pause (06) are states where the burner is already off.
    HeaterState cooling{};
    const auto cooling_frame = hex("abba11cc" "02" "01" "16" "03" "01" "0c" "00" "36" "001a" "00" "00" "0000" "0000" "bb");
    assert(driver.parse(cooling_frame, cooling) == ParseResult::OK);
    assert(cooling.power.valid && !cooling.power.value);
    assert(cooling.raw_running_state.valid && cooling.raw_running_state.value == 2);
    assert(state.automatic_heating_enabled.valid && state.automatic_heating_enabled.value);
    assert(state.supply_voltage_v.valid && state.supply_voltage_v.value == 20.0f);
    assert(state.cabin_temperature_c.valid && state.cabin_temperature_c.value == 18.0f);
    assert(state.case_temperature_c.valid && state.case_temperature_c.value == 200.0f);
    assert(state.altitude_m.valid && state.altitude_m.value == 50.0f);
    assert(state.error_code.valid && state.error_code.value == 0);
  }

  // Gear changes are relative (A2 up / A3 down); switching from thermostat also
  // prepends the "manual" code AC. From manual to thermostat uses AD.
  {
    HeaterState state{};
    state.valid = true;
    state.power = {true, true};
    state.operating_mode = {OperatingMode::MANUAL_LEVEL, true};
    state.manual_level = {3, true};
    const CommandBatch up = driver.manual_level(state, 0, 4);
    assert(up.sendable() && up.size() == 1 && (*up.frame_at(0))[4] == 0xA2);
    const CommandBatch down = driver.manual_level(state, 0, 2);
    assert(down.sendable() && down.size() == 1 && (*down.frame_at(0))[4] == 0xA3);
    assert(driver.manual_level(state, 0, 3).empty());

    state.operating_mode = {OperatingMode::THERMOSTAT, true};
    const CommandBatch to_manual = driver.manual_level(state, 0, 4);
    assert(to_manual.sendable() && to_manual.size() == 2);
    assert((*to_manual.frame_at(0))[4] == 0xAC);
    assert((*to_manual.frame_at(1))[4] == 0xA2);

    state.operating_mode = {OperatingMode::MANUAL_LEVEL, true};
    state.reported_temperature_unit = {TemperatureUnit::CELSIUS, true};
    const CommandBatch to_thermostat = driver.temperature_c(state, 0, 23.0f);
    assert(to_thermostat.sendable() && to_thermostat.size() == 2);
    assert((*to_thermostat.frame_at(0))[4] == 0xAD);
    assert((*to_thermostat.frame_at(1))[3] == 0xDB && (*to_thermostat.frame_at(1))[4] == 23);

    // Setpoint range: 5 C is accepted by the FDik U7 thermostat, 4 is not.
    assert(driver.min_target_temperature_c() == 5.0f);
    assert(driver.max_target_temperature_c() == 36.0f);
    const CommandBatch five = driver.temperature_c(state, 0, 5.0f);
    assert(five.sendable());
    const CommandBatch four = driver.temperature_c(state, 0, 4.0f);
    assert(four.result() == CommandResult::INVALID_VALUE);
    const CommandBatch high = driver.temperature_c(state, 0, 37.0f);
    assert(high.result() == CommandResult::INVALID_VALUE);
  }

  // Config query (DC) and the offsets reply, which merges onto the current
  // status-derived state instead of replacing it.
  {
    const CommandBatch query = driver.config_query();
    assert(query.sendable());
    const CommandFrame *f = query.frame_at(0);
    assert((*f)[2] == 0x04 && (*f)[3] == 0xDC);

    HeaterState state{};
    state.valid = true;
    state.power = {true, true};
    state.supply_voltage_v = {13.0f, true};
    const auto dc = hex("abba04dc" "06" "09" "00" "00");
    assert(driver.parse(dc, state) == ParseResult::OK);
    assert(state.startup_offset.valid && state.startup_offset.value == 6);
    assert(state.shutdown_offset.valid && state.shutdown_offset.value == 9);
    assert(state.power.valid && state.power.value);  // status fields survived
    assert(state.supply_voltage_v.valid && state.supply_voltage_v.value == 13.0f);

    // The next status frame must not wipe the offsets received from DC.
    const auto cc = hex("abba11cc02011e010d0010200100000000000000" "00");
    assert(driver.parse(cc, state) == ParseResult::OK);
    assert(state.startup_offset.valid && state.startup_offset.value == 6);
    assert(state.shutdown_offset.valid && state.shutdown_offset.value == 9);

    const CommandBatch start = driver.startup_offset(state, 0, 7);
    assert(start.sendable());
    const CommandFrame *sf = start.frame_at(0);
    assert((*sf)[3] == 0xDA && (*sf)[4] == 7 && (*sf)[5] == 9);
    const CommandBatch stop = driver.shutdown_offset(state, 0, 4);
    assert(stop.sendable());
    const CommandFrame *stf = stop.frame_at(0);
    assert((*stf)[3] == 0xDA && (*stf)[4] == 6 && (*stf)[5] == 4);
    assert(driver.startup_offset(state, 0, 6).result() == CommandResult::NO_CHANGE);
  }

  // Ventilation (A4), high altitude (A5) and the unit switches (A7-A9, AA).
  {
    HeaterState state{};
    state.valid = true;
    state.raw_running_state = {0, true};
    state.high_altitude_enabled = {false, true};
    state.reported_temperature_unit = {TemperatureUnit::CELSIUS, true};
    state.reported_altitude_unit = {AltitudeUnit::METRES, true};
    const CommandBatch vent = driver.ventilation(state, 0);
    assert(vent.sendable() && (*vent.frame_at(0))[4] == 0xA4);
    const CommandBatch alt = driver.high_altitude(state, 0, true);
    assert(alt.sendable() && (*alt.frame_at(0))[4] == 0xA5);
    assert(driver.high_altitude(state, 0, false).result() == CommandResult::NO_CHANGE);
    const CommandBatch fahrenheit = driver.temperature_unit(state, 0, TemperatureUnit::FAHRENHEIT);
    assert(fahrenheit.sendable() && (*fahrenheit.frame_at(0))[4] == 0xA8);
    assert(driver.temperature_unit(state, 0, TemperatureUnit::CELSIUS).result() == CommandResult::NO_CHANGE);
    const CommandBatch feet = driver.altitude_unit(state, 0, AltitudeUnit::IMPERIAL);
    assert(feet.sendable() && (*feet.frame_at(0))[4] == 0xAA);
    assert(driver.altitude_unit(state, 0, AltitudeUnit::METRES).result() == CommandResult::NO_CHANGE);
  }

  // Heat is a toggle: starting and stopping send the same A1 frame, and the
  // direction comes from the reported state. No-change when already there.
  {
    HeaterState state{};
    state.valid = true;
    state.power = {false, true};
    const CommandBatch on = driver.power(state, 0, true);
    assert(on.sendable() && (*on.frame_at(0))[4] == 0xA1);
    state.power = {true, true};
    const CommandBatch off = driver.power(state, 0, false);
    assert(off.sendable() && (*off.frame_at(0))[4] == 0xA1);
    assert(driver.power(state, 0, true).result() == CommandResult::NO_CHANGE);
    state.power = {false, true};
    assert(driver.power(state, 0, false).result() == CommandResult::NO_CHANGE);
  }
  return 0;
}
