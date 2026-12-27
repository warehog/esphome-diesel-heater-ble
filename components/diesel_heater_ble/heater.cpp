#include "heater.h"

#if defined(USE_ESP32) && defined(USE_CLIMATE)
#include "climate.h"
#endif

#if defined(USE_ESP32) && defined(USE_SENSOR)
#include "esphome/components/sensor/sensor.h"
#endif

#if defined(USE_ESP32) && defined(USE_NUMBER)
#include "esphome/components/number/number.h"
#endif

#if defined(USE_ESP32) && defined(USE_SWITCH)
#include "esphome/components/switch/switch.h"
#endif

#if defined(USE_ESP32) && defined(USE_TIME)
#include "esphome/components/time/real_time_clock.h"
#endif

#include <cmath>

#ifdef USE_ESP32

namespace esphome {
namespace diesel_heater_ble {

const char *TAG = "diesel_heater_ble";

namespace {

#if defined(USE_ESP32) && (defined(USE_SENSOR) || defined(USE_NUMBER))
template<typename T> float sensor_value(const T &value) { return static_cast<float>(value); }

template<> float sensor_value(const TemperatureUnit &value) {
  return static_cast<float>(static_cast<uint8_t>(value));
}

template<> float sensor_value(const AltitudeUnit &value) {
  return static_cast<float>(static_cast<uint8_t>(value));
}
#endif

#if defined(USE_ESP32) && defined(USE_SENSOR)
template<typename T> void publish_sensor_field(sensor::Sensor *sensor, const StateField<T> &field) {
  if (sensor == nullptr) {
    return;
  }
  if (!field.valid) {
    if (!std::isnan(sensor->state)) {
      sensor->publish_state(NAN);
    }
    return;
  }
  const float value = sensor_value(field.value);
  if (std::isnan(sensor->state) || sensor->state != value) {
    sensor->publish_state(value);
  }
}

void publish_timed_sensor_field(sensor::Sensor *sensor, const TimedField &field) {
  if (sensor == nullptr) {
    return;
  }
  if (!field.valid) {
    if (!std::isnan(sensor->state)) {
      sensor->publish_state(NAN);
    }
    return;
  }
  const float value = static_cast<float>(field.value);
  if (std::isnan(sensor->state) || sensor->state != value) {
    sensor->publish_state(value);
  }
}
#endif

#if defined(USE_ESP32) && defined(USE_NUMBER)
template<typename T> void publish_number_field(number::Number *number, const StateField<T> &field) {
  if (number == nullptr) {
    return;
  }
  if (!field.valid) {
    if (!std::isnan(number->state)) {
      number->publish_state(NAN);
    }
    return;
  }
  const float value = sensor_value(field.value);
  if (std::isnan(number->state) || number->state != value) {
    number->publish_state(value);
  }
}
#endif

}  // namespace

void DieselHeaterBLE::setup() {
  // A MAC typed in HA from an earlier run (NVS) beats the mac_address compiled
  // into the YAML: the heater is bound in the field, once, without a reflash.
  this->heater_mac_pref_ = global_preferences->make_preference<uint64_t>(0x6D414342u, true);
  uint64_t stored = 0;
  if (this->heater_mac_pref_.load(&stored) && stored != 0) {
    this->parent()->set_address(stored);
    this->heater_mac_ = stored;
    this->heater_mac_restored_ = true;
    ESP_LOGI(TAG, "Using stored heater MAC %s", format_heater_mac(stored).c_str());
  } else {
    this->heater_mac_ = this->parent()->get_address();
  }
  this->publish_heater_mac_();
#if defined(USE_ESP32) && defined(USE_NUMBER)
  if (this->set_temp_number_ != nullptr) {
    this->set_temp_number_->traits.set_min_value(this->min_target_temperature_c());
    this->set_temp_number_->traits.set_max_value(this->max_target_temperature_c());
  }
#endif
#if defined(USE_ESP32) && defined(USE_SWITCH)
  if (this->bluetooth_switch_ != nullptr) this->bluetooth_switch_->publish_state(true);
#endif
}

void DieselHeaterBLE::apply_heater_mac_(uint64_t mac, bool persist) {
  if (persist) {
    this->heater_mac_pref_.save(&mac);
    this->heater_mac_restored_ = true;
  }
  if (mac == this->heater_mac_) {
    this->publish_heater_mac_();
    return;
  }
  ESP_LOGI(TAG, "Heater MAC set to %s", mac == 0 ? "(none)" : format_heater_mac(mac).c_str());
  // Tear the old link down first: the gattc keeps the previous remote_bda until
  // the next connect, and a connect issued while the stack is still
  // DISCONNECTING is dropped. supervise_link_ re-enables the client after 2 s.
  this->clear_connection_state_();
  this->parent()->set_enabled(false);
  this->parent()->set_address(mac);
  this->heater_mac_ = mac;
  if (mac != 0) {
    this->reenable_pending_ = true;
    this->reconnect_at_ms_ = millis() + 2000;
  } else {
    this->reenable_pending_ = false;
  }
  this->publish_heater_mac_();
}

void DieselHeaterBLE::on_mac_text(const std::string &value) {
  uint64_t mac = 0;
  if (!parse_heater_mac(value, mac)) {
    ESP_LOGW(TAG, "Ignoring invalid heater MAC '%s' (expected AA:BB:CC:DD:EE:FF)", value.c_str());
    // Put the value in use back into the input instead of keeping the typo.
    this->publish_heater_mac_();
    return;
  }
  this->apply_heater_mac_(mac, true);
}

void DieselHeaterBLE::publish_heater_mac_() {
#if defined(USE_ESP32) && defined(USE_TEXT)
  if (this->mac_text_ == nullptr) return;
  const std::string mac = format_heater_mac(this->heater_mac_);
  if (this->mac_text_->state != mac) this->mac_text_->publish_state(mac);
#endif
}

void DieselHeaterBLE::loop() {
  const uint32_t now = millis();
  this->supervise_link_(now);
  this->dispatch_delivery_events_();
  this->delivery_.tick(now, [this](const CommandFrame &frame) {
    CommandFrame writable_frame = frame;
    return this->ble_write_chr(this->parent()->get_gattc_if(), this->parent()->get_remote_bda(),
                               this->write_handle_ != 0 ? this->write_handle_ : this->handle_, writable_frame.data(),
                               writable_frame.size());
  });
  this->dispatch_delivery_events_();
  this->log_delivery_failure_();
  if (this->delivery_.transport_blocked()) {
    // A submitted write without its completion leaves the controller outcome
    // unknown, so delivery refuses all further work until the connection
    // generation ends. Waiting for state_timeout kept the link dead for its
    // whole window on a controller that merely answered slowly; rebuild it now.
    ESP_LOGW(TAG, "Write completion timed out; rebuilding BLE link");
    this->request_reconnect_(now);
    return;
  }
#if defined(USE_ESP32) && defined(USE_TIME)
  this->try_clock_sync_(now);
#endif
  if (this->lifecycle_.connected()) {
    if (now - this->last_request_ >= this->poll_interval_ms_) {
      const ProtocolDriver *driver = this->selection_.driver();
      if (driver != nullptr) {
        const CommandAdmission admission = this->lifecycle_.admit(capability_bits(Capability::STATUS), true);
        if (admission == CommandAdmission::READY) {
          // Slow configuration poll (BAAB: thermostat offsets). Protocols
          // without a config query answer UNSUPPORTED and are stamped once.
          bool config_requested = false;
          if (now - this->last_config_poll_ >= 5000) {
            const CommandBatch config = driver->config_query();
            if (config.sendable()) {
              const DeliveryEnqueueResult config_result = this->delivery_.enqueue_poll(config);
              this->log_delivery_enqueue_(config_result);
              if (config_result == DeliveryEnqueueResult::QUEUED) {
                this->last_config_poll_ = now;
                this->last_request_ = now;
                config_requested = true;
              } else if (config_result == DeliveryEnqueueResult::TRANSPORT_BLOCKED) {
                this->last_config_poll_ = now;
                config_requested = true;
              }
              // POLL_SUPPRESSED: the link was busy with a status poll; leave
              // the deadline untouched and take the next idle slot.
            } else {
              this->last_config_poll_ = now;
            }
          }
          if (!config_requested) {
            const CommandBatch batch = driver->status(this->passkey_);
            const DeliveryEnqueueResult result = this->delivery_.enqueue_poll(batch);
            // A blocked transport rejects every enqueue until the link is
            // rebuilt (handled above); advancing last_request_ keeps the loop
            // from rebuilding the same batch on every pass while that is pending.
            if (result == DeliveryEnqueueResult::QUEUED || result == DeliveryEnqueueResult::POLL_SUPPRESSED ||
                result == DeliveryEnqueueResult::TRANSPORT_BLOCKED)
              this->last_request_ = now;
            this->log_delivery_enqueue_(result);
          }
        } else {
          this->log_admission_rejection_(admission);
        }
      } else if (this->selection_.should_probe()) {
        // App-derived shared discovery probe: configured passkey, command 1,
        // value 0. It does not select a driver on its own.
        CommandBatch probe = this->selection_.discovery_probe(this->passkey_);
        const DeliveryEnqueueResult queued = this->delivery_.enqueue_control(probe);
        ESP_LOGD(TAG, "Probe probes=%u size=%u result=%u queued=%u", static_cast<unsigned>(this->selection_.probes_sent()),
                 static_cast<unsigned>(probe.size()), static_cast<unsigned>(probe.result()), static_cast<unsigned>(queued));
        if (queued == DeliveryEnqueueResult::QUEUED) this->selection_.record_probe();
        // A blocked transport is rebuilt in loop(); keep the next probe slot
        // for the next pass instead of rebuilding the batch on every tick.
        if (queued == DeliveryEnqueueResult::QUEUED || queued == DeliveryEnqueueResult::TRANSPORT_BLOCKED)
          this->last_request_ = now;
        this->log_delivery_enqueue_(queued);
      } else if (!this->discovery_timeout_logged_) {
        if (this->selection_.invalid_response_seen()) {
          this->log_lifecycle_("Protocol discovery failed: invalid response.");
        } else {
          this->log_lifecycle_("Protocol discovery timed out: no response.");
        }
        this->discovery_timeout_logged_ = true;
      }
    }
    if (this->lifecycle_.can_publish_state()) this->update_sensors(this->state_);
  }
}

void DieselHeaterBLE::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                          esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT:
      this->log_lifecycle_("GATT client opened.");
      this->clear_connection_state_();
      this->lifecycle_.begin_connection();
      break;

    case ESP_GATTC_DISCONNECT_EVT:
      this->log_lifecycle_("GATT client disconnected.");
      this->node_state = esp32_ble_tracker::ClientState::DISCONNECTING;
      this->clear_connection_state_();
      break;

    case ESP_GATTC_SEARCH_CMPL_EVT:
      if (param->search_cmpl.status != ESP_GATT_OK) {
        ESP_LOGD(TAG, "Service search failed, status: %d", param->search_cmpl.status);
        this->clear_connection_state_();
        break;
      }
      if (!this->ble_register_for_notify(this->parent()->get_gattc_if(), this->parent()->get_remote_bda()))
        this->clear_connection_state_();
      break;

    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      if (param->reg_for_notify.status != ESP_GATT_OK) {
        ESP_LOGD(TAG, "Register for notify failed, status: %d", param->reg_for_notify.status);
        this->clear_connection_state_();
        break;
      }
      this->node_state = esp32_ble_tracker::ClientState::ESTABLISHED;
      this->lifecycle_.set_established();
      break;

    case ESP_GATTC_NOTIFY_EVT:
      if (param->notify.conn_id != this->parent()->get_conn_id())
        break;
      if (param->notify.handle == this->handle_) {
        std::vector<uint8_t> data(param->notify.value, param->notify.value + param->notify.value_len);
        this->on_notification_received(data);
      }
      break;

    case ESP_GATTC_WRITE_CHAR_EVT:
      if (param->write.conn_id == this->parent()->get_conn_id() &&
          param->write.handle == (this->write_handle_ != 0 ? this->write_handle_ : this->handle_)) {
        const bool write_ok = param->write.status == ESP_GATT_OK;
        this->delivery_.on_write_complete(millis(), write_ok);
        const ProtocolDriver *driver = this->selection_.driver();
        if (write_ok && driver != nullptr && !driver->echoes_command()) this->delivery_.confirm_written();
      }
      break;

    case ESP_GATTC_READ_CHAR_EVT:
      break;

    default:
      ESP_LOGD(TAG, "Unhandled GATT event: %d", event);
      break;
  }
}

bool DieselHeaterBLE::ble_write_chr(esp_gatt_if_t gattc_if, esp_bd_addr_t remote_bda, uint16_t handle, uint8_t *data,
                                    uint16_t len) {
  esp_err_t ret =
      esp_ble_gattc_write_char(gattc_if, this->parent()->get_conn_id(), handle, len, data, ESP_GATT_WRITE_TYPE_RSP,
                               ESP_GATT_AUTH_REQ_NONE);
  if (ret != ESP_OK) {
    ESP_LOGD(TAG, "Write characteristic failed, status: %d", ret);
    return false;
  } else {
  }
  return true;
}

bool DieselHeaterBLE::ble_read_chr(esp_gatt_if_t gattc_if, esp_bd_addr_t remote_bda, uint16_t handle) {
  esp_err_t ret = esp_ble_gattc_read_char(gattc_if, 0, handle, ESP_GATT_AUTH_REQ_NONE);
  if (ret != ESP_OK) {
    ESP_LOGD(TAG, "Read characteristic failed, status: %d", ret);
    return false;
  }
  return true;
}

bool DieselHeaterBLE::ble_register_for_notify(esp_gatt_if_t gattc_if, esp_bd_addr_t remote_bda) {
  auto *service = this->parent()->get_service(this->service_uuid_);
  auto *chr = this->parent()->get_characteristic(this->service_uuid_, this->characteristic_uuid_);
  if (chr == nullptr && service != nullptr) {
    // AirHeaterCC controllers do not pin the notify characteristic: the app
    // subscribes to whatever characteristic in the service advertises notify.
    for (auto *candidate : service->characteristics) {
      if (candidate == nullptr) continue;
      if ((candidate->properties & ESP_GATT_CHAR_PROP_BIT_NOTIFY) == 0) continue;
      chr = candidate;
      ESP_LOGI(TAG, "Notify characteristic %04x (auto-detected)", candidate->handle);
      break;
    }
  }
  if (chr == nullptr) {
    ESP_LOGW(TAG, "Notify characteristic not found in service %s.", this->service_uuid_str_.c_str());
    return false;
  }
  this->handle_ = chr->handle;
  // The write characteristic may be a different attribute (FFF2 next to a
  // notify FFF1 on AirHeaterCC controllers); fall back to the notify handle.
  auto *write_chr = this->parent()->get_characteristic(this->service_uuid_, this->write_uuid_);
  if (write_chr == nullptr && service != nullptr) {
    for (auto *candidate : service->characteristics) {
      if (candidate == nullptr || candidate->handle == this->handle_) continue;
      if ((candidate->properties & (ESP_GATT_CHAR_PROP_BIT_WRITE | ESP_GATT_CHAR_PROP_BIT_WRITE_NR)) == 0) continue;
      write_chr = candidate;
      break;
    }
  }
  this->write_handle_ = write_chr != nullptr ? write_chr->handle : this->handle_;
  ESP_LOGD(TAG, "Notify handle=%u write handle=%u", this->handle_, this->write_handle_);
  if (write_chr == nullptr) ESP_LOGW(TAG, "Write characteristic not found, writing to the notify handle.");
  this->lifecycle_.set_characteristic_handle(this->handle_);
  esp_err_t ret = esp_ble_gattc_register_for_notify(gattc_if, remote_bda, this->handle_);
  if (ret != ESP_OK) {
    ESP_LOGD(TAG, "Register for notify failed, status: %d", ret);
    return false;
  }
  return true;
}

void DieselHeaterBLE::on_notification_received(const std::vector<uint8_t> &data) {
  if (!this->lifecycle_.transport_ready()) return;
  // Seed with the current state: BAAB configuration replies merge onto it.
  HeaterState parsed = this->state_;
  ParseResult result{};
  if (!this->selection_.parse(data, parsed, result)) {
    if (!this->discovery_response_failure_logged_) {
      ESP_LOGD(TAG, "Ignored response, parse result: %u", static_cast<unsigned>(result));
      this->discovery_response_failure_logged_ = true;
    }
    return;
  }
  this->state_ = parsed;
  this->last_frame_ms_ = millis();
  this->staleness_reported_ = false;
  const ProtocolDriver *driver = this->selection_.driver();
  if (driver == nullptr) {
    return;
  }
  this->lifecycle_.confirm_response(driver->capabilities());
  const uint32_t now = millis();
  this->delivery_.on_response(now, parsed.acknowledged_command.valid, parsed.acknowledged_command.value,
                              this->state_matches_current_command_(parsed));
  this->last_update_ = now;
}

float DieselHeaterBLE::min_target_temperature_c() const {
  const ProtocolDriver *driver = this->selection_.driver();
  if (driver == nullptr) driver = this->selection_.configured_driver();
  return driver != nullptr ? driver->min_target_temperature_c() : EntityControlPolicy::kMinTemperatureC;
}

float DieselHeaterBLE::max_target_temperature_c() const {
  const ProtocolDriver *driver = this->selection_.driver();
  if (driver == nullptr) driver = this->selection_.configured_driver();
  return driver != nullptr ? driver->max_target_temperature_c() : EntityControlPolicy::kMaxTemperatureC;
}

EntityCommandResult DieselHeaterBLE::admit_command_(EntityOperation operation, float value) {
  // The setpoint range depends on the protocol: AA starts at 8 C, BAAB at 5 C.
  const bool value_valid =
      operation == EntityOperation::TEMPERATURE_C
          ? EntityControlPolicy::valid_temperature_c(value, this->min_target_temperature_c(),
                                                     this->max_target_temperature_c())
          : EntityControlPolicy::valid(operation, value);
  const CommandAdmission admission =
      this->lifecycle_.admit(EntityControlPolicy::required_capabilities(operation), value_valid);
  if (admission != CommandAdmission::READY) this->log_admission_rejection_(admission);
  return EntityControlPolicy::from_admission(admission);
}

EntityCommandResult DieselHeaterBLE::dispatch_command_(EntityCommandResult admission, const CommandBatch *batch,
                                                        uint32_t transaction_id) {
  if (admission != EntityCommandResult::QUEUED) return admission;
  if (batch == nullptr || !batch->sendable()) {
    if (batch != nullptr) this->log_batch_rejection_(batch->result());
    return batch == nullptr ? EntityCommandResult::DELIVERY_REJECTED : EntityControlPolicy::from_batch(batch->result());
  }
  const DeliveryEnqueueResult result = this->delivery_.enqueue_control(*batch, transaction_id);
  this->log_delivery_enqueue_(result);
  return EntityControlPolicy::from_delivery(result);
}

void DieselHeaterBLE::dispatch_delivery_events_() {
  DeliveryEvent event;
  while (this->delivery_.consume_event(event)) {
#if defined(USE_ESP32) && defined(USE_TIME)
    if (event.tag == kClockSyncDeliveryTag) {
      this->clock_sync_.delivery_completed(millis(), event.success);
      continue;
    }
#endif
#if defined(USE_ESP32) && defined(USE_CLIMATE)
    if (this->climate_ != nullptr) this->climate_->on_control_delivery(event.tag, event.success);
#endif
  }
}

#if defined(USE_ESP32) && defined(USE_TIME)
void DieselHeaterBLE::try_clock_sync_(uint32_t now) {
  if (this->time_ == nullptr) return;
  const auto current_time = this->time_->now();
  ClockTime clock_time{current_time.is_valid(), current_time.hour, current_time.minute};
  uint16_t minutes_since_midnight = 0;
  if (!ClockSyncRuntime::minutes_since_midnight(clock_time, minutes_since_midnight)) return;

  const ProtocolDriver *driver = this->selection_.driver();
  if (driver != nullptr && !has_capability(driver->capabilities(), Capability::CLOCK)) return;
  const bool ready = this->lifecycle_.can_publish_state() && this->state_.valid && driver != nullptr;
  const bool delivery_idle = this->delivery_.empty() && this->delivery_.phase() == DeliveryPhase::IDLE;
  if (!this->clock_sync_.should_enqueue(now, ready, delivery_idle, clock_time)) return;

  const CommandBatch batch = driver->clock(this->passkey_, minutes_since_midnight);
  const DeliveryEnqueueResult result = this->delivery_.enqueue_control(batch, kClockSyncDeliveryTag);
  if (result == DeliveryEnqueueResult::QUEUED) {
    this->clock_sync_.queued(now);
  } else {
    this->log_delivery_enqueue_(result);
  }
}
#endif

bool DieselHeaterBLE::state_matches_current_command_(const HeaterState &state) const {
  const CommandFrame *frame = this->delivery_.current_frame();
  if (frame == nullptr || !state.valid) return false;
  // BAAB controllers do not echo a command: they answer with a fresh status
  // frame, so any status after the write acknowledges the pending control.
  if (state.variant == ProtocolVariant::BAAB_ABBA) return true;
  const AACommand command = static_cast<AACommand>((*frame)[4]);
  const uint16_t wire_value = static_cast<uint16_t>((*frame)[5]) | (static_cast<uint16_t>((*frame)[6]) << 8U);
  switch (command) {
    case AACommand::STATUS:
      return true;
    case AACommand::POWER:
      return state.power.valid && state.power.value == (wire_value != 0);
    case AACommand::MODE:
      return state.operating_mode.valid &&
             ((wire_value == 1 && state.operating_mode.value == OperatingMode::MANUAL_LEVEL) ||
              (wire_value == 2 && state.operating_mode.value == OperatingMode::THERMOSTAT));
    case AACommand::VALUE:
      if (state.operating_mode.valid && state.operating_mode.value == OperatingMode::MANUAL_LEVEL)
        return state.manual_level.valid && state.manual_level.value == wire_value;
      if (state.operating_mode.valid && state.operating_mode.value == OperatingMode::THERMOSTAT &&
          state.target_temperature_c.valid) {
        float expected_c = static_cast<float>(wire_value);
        if (state.reported_temperature_unit.valid && state.reported_temperature_unit.value == TemperatureUnit::FAHRENHEIT)
          expected_c = (expected_c - 32.0f) * (5.0f / 9.0f);
        return std::fabs(state.target_temperature_c.value - expected_c) < 0.01f;
      }
      return false;
    case AACommand::TEMPERATURE_OFFSET: {
      if (!state.temperature_offset_c.valid || !state.reported_temperature_unit.valid) return false;
      const int16_t raw_offset = static_cast<int16_t>(wire_value);
      float expected_c = static_cast<float>(raw_offset);
      if (state.reported_temperature_unit.value == TemperatureUnit::FAHRENHEIT)
        expected_c *= 5.0f / 9.0f;
      return std::fabs(state.temperature_offset_c.value - expected_c) < 0.01f;
    }
    default:
      return false;
  }
}

void DieselHeaterBLE::log_admission_rejection_(CommandAdmission result) {
  const uint32_t now = millis();
  if (result == this->last_admission_rejection_ && now - this->last_rejection_log_ < 5000) return;
  this->last_admission_rejection_ = result;
  this->last_rejection_log_ = now;
  ESP_LOGD(TAG, "Command rejected, admission: %u", static_cast<unsigned>(result));
}

void DieselHeaterBLE::log_batch_rejection_(CommandResult result) {
  const uint32_t now = millis();
  if (result == this->last_batch_rejection_ && now - this->last_rejection_log_ < 5000) return;
  this->last_batch_rejection_ = result;
  this->last_rejection_log_ = now;
  ESP_LOGD(TAG, "Command rejected, result: %u", static_cast<unsigned>(result));
}

void DieselHeaterBLE::log_delivery_enqueue_(DeliveryEnqueueResult result) {
  if (result == DeliveryEnqueueResult::QUEUED) return;
  const uint32_t now = millis();
  if (result == this->last_delivery_enqueue_ && now - this->last_delivery_log_ < 5000) return;
  this->last_delivery_enqueue_ = result;
  this->last_delivery_log_ = now;
  ESP_LOGD(TAG, "Command delivery not queued, result: %u", static_cast<unsigned>(result));
}

void DieselHeaterBLE::log_delivery_failure_() {
  const DeliveryFailure failure = this->delivery_.last_failure();
  if (failure == DeliveryFailure::NONE || failure == this->last_delivery_failure_) return;
  const uint32_t now = millis();
  if (now - this->last_delivery_log_ < 1000) return;
  this->last_delivery_failure_ = failure;
  this->last_delivery_log_ = now;
  ESP_LOGD(TAG, "Command delivery failed, reason: %u", static_cast<unsigned>(failure));
}

void DieselHeaterBLE::log_lifecycle_(const char *message) {
  const uint32_t now = millis();
  if (now - this->last_lifecycle_log_ < 1000) return;
  this->last_lifecycle_log_ = now;
  ESP_LOGD(TAG, "%s", message);
}

void DieselHeaterBLE::on_bluetooth_switch(bool state) {
  if (state == this->bluetooth_enabled_) return;
  this->bluetooth_enabled_ = state;
  if (this->bluetooth_switch_ != nullptr) this->bluetooth_switch_->publish_state(state);
  if (!state) {
    ESP_LOGI(TAG, "BLE link switched off; releasing the heater for the phone app");
    this->clear_connection_state_();
    this->reenable_pending_ = false;
    this->parent()->set_enabled(false);
  } else {
    ESP_LOGI(TAG, "BLE link switched on; reconnecting");
    this->reenable_pending_ = true;
    this->reconnect_at_ms_ = millis() + 2000;
  }
}

void DieselHeaterBLE::supervise_link_(uint32_t now) {
  if (!this->bluetooth_enabled_) return;
  // A reconnect that was requested by the staleness guard: re-enable the client
  // only after the disconnect had time to run, otherwise the stack drops the
  // request and the link stays dead until the next reboot.
  if (this->reenable_pending_) {
    if (static_cast<int32_t>(now - this->reconnect_at_ms_) < 0) return;
    this->reenable_pending_ = false;
    ESP_LOGI(TAG, "Re-enabling BLE client");
    this->parent()->set_enabled(true);
    return;
  }
  if (!this->lifecycle_.connected() || this->last_frame_ms_ == 0) return;
  if (static_cast<uint32_t>(now - this->last_frame_ms_) <= this->state_timeout_ms_) return;
  // The connection reports ESTABLISHED while the controller no longer answers:
  // writes leave the ESP, no echo comes back, state stays frozen and every
  // command burns its whole retry budget. Publish the truth once, then rebuild
  // the link so notification registration is redone.
  if (!this->staleness_reported_) {
    this->staleness_reported_ = true;
    ESP_LOGW(TAG, "No controller frame for %u ms; forcing BLE reconnect",
             static_cast<unsigned>(now - this->last_frame_ms_));
  }
  this->request_reconnect_(now);
}

void DieselHeaterBLE::request_reconnect_(uint32_t now) {
  this->clear_connection_state_();
  this->node_state = esp32_ble_tracker::ClientState::DISCONNECTING;
  this->parent()->set_enabled(false);
  this->reenable_pending_ = true;
  this->reconnect_at_ms_ = now + 2000;
}

void DieselHeaterBLE::clear_connection_state_() {
  this->delivery_.disconnect();
#if defined(USE_ESP32) && defined(USE_TIME)
  this->clock_sync_.reset_connection();
#endif
  this->lifecycle_.disconnect();
  const AvailabilityMask unavailable_entities = this->availability_.disconnect();
  this->handle_ = 0;
  this->last_frame_ms_ = 0;
  this->staleness_reported_ = false;
  this->selection_.reset();
  this->state_.invalidate();
  this->last_request_ = 0;
  this->last_update_ = 0;
  this->discovery_response_failure_logged_ = false;
  this->discovery_timeout_logged_ = false;
  this->last_admission_rejection_ = CommandAdmission::READY;
  this->last_batch_rejection_ = CommandResult::READY;
  this->last_delivery_enqueue_ = DeliveryEnqueueResult::QUEUED;
  this->last_delivery_failure_ = DeliveryFailure::NONE;
#if defined(USE_ESP32) && defined(USE_CLIMATE)
  if (this->climate_ != nullptr) this->climate_->on_heater_disconnect();
#endif
#if defined(USE_ESP32) && defined(USE_SWITCH)
  if (this->power_switch_ != nullptr) this->power_switch_->set_has_state(false);
  if (this->automatic_heating_switch_ != nullptr) this->automatic_heating_switch_->set_has_state(false);
  if (this->high_altitude_switch_ != nullptr) this->high_altitude_switch_->set_has_state(false);
#endif
  if (unavailable_entities != 0) this->publish_unavailable_entities_(unavailable_entities);
}

void DieselHeaterBLE::publish_unavailable_entities_(AvailabilityMask entities) {
  const auto unavailable = [entities](AvailabilityEntity identity, auto entity, const auto &publish) {
    if ((entities & availability_bit(identity)) != 0) publish(entity);
  };
#if defined(USE_ESP32) && defined(USE_SENSOR)
  const auto unavailable_sensor = [](sensor::Sensor *entity) {
    if (entity != nullptr) entity->publish_state(NAN);
  };
  unavailable(AvailabilityEntity::RUNNING_STATE, this->running_state_, unavailable_sensor);
  unavailable(AvailabilityEntity::ERROR_CODE, this->error_code_, unavailable_sensor);
  unavailable(AvailabilityEntity::RUNNING_STEP, this->running_step_, unavailable_sensor);
  unavailable(AvailabilityEntity::ALTITUDE, this->altitude_, unavailable_sensor);
  unavailable(AvailabilityEntity::RUNNING_MODE, this->running_mode_, unavailable_sensor);
  unavailable(AvailabilityEntity::SET_LEVEL, this->set_level_, unavailable_sensor);
  unavailable(AvailabilityEntity::SET_TEMP, this->set_temp_, unavailable_sensor);
  unavailable(AvailabilityEntity::SUPPLY_VOLTAGE, this->supply_voltage_, unavailable_sensor);
  unavailable(AvailabilityEntity::CASE_TEMP, this->case_temp_, unavailable_sensor);
  unavailable(AvailabilityEntity::CAB_TEMP, this->cab_temp_, unavailable_sensor);
  unavailable(AvailabilityEntity::START_TIME, this->start_time_, unavailable_sensor);
  unavailable(AvailabilityEntity::AUTO_TIME, this->auto_time_, unavailable_sensor);
  unavailable(AvailabilityEntity::RUN_TIME, this->run_time_, unavailable_sensor);
  unavailable(AvailabilityEntity::IS_AUTO, this->is_auto_, unavailable_sensor);
  unavailable(AvailabilityEntity::LANGUAGE, this->language_, unavailable_sensor);
  unavailable(AvailabilityEntity::TEMP_OFFSET, this->temp_offset_, unavailable_sensor);
  unavailable(AvailabilityEntity::TANK_VOLUME, this->tank_volume_, unavailable_sensor);
  unavailable(AvailabilityEntity::OIL_PUMP_TYPE, this->oil_pump_type_, unavailable_sensor);
  unavailable(AvailabilityEntity::RF433_ON_OFF, this->rf433_on_off_, unavailable_sensor);
  unavailable(AvailabilityEntity::TEMP_UNIT, this->temp_unit_, unavailable_sensor);
  unavailable(AvailabilityEntity::ALTITUDE_UNIT, this->altitude_unit_, unavailable_sensor);
  unavailable(AvailabilityEntity::AUTOMATIC_HEATING, this->automatic_heating_, unavailable_sensor);
#endif
#if defined(USE_ESP32) && defined(USE_NUMBER)
  const auto unavailable_number = [](number::Number *entity) {
    if (entity != nullptr) entity->publish_state(NAN);
  };
  unavailable(AvailabilityEntity::POWER_LEVEL_NUMBER, this->power_level_number_, unavailable_number);
  unavailable(AvailabilityEntity::SET_TEMP_NUMBER, this->set_temp_number_, unavailable_number);
  unavailable(AvailabilityEntity::TEMPERATURE_OFFSET_NUMBER, this->temperature_offset_number_, unavailable_number);
#endif
}

#if defined(USE_ESP32) && defined(USE_CLIMATE)
void DieselHeaterBLE::update_climate(const HeaterState &new_state) {
  if (this->climate_ == nullptr) {
    return;
  }

  this->climate_->sync_from_heater(new_state);

  this->climate_->publish_state();
}
#endif

void DieselHeaterBLE::update_sensors(const HeaterState &new_state) {
  if (!new_state.valid || !this->lifecycle_.can_publish_state()) {
    return;
  }

#if defined(USE_ESP32) && defined(USE_CLIMATE)
  this->update_climate(new_state);
#endif

#if defined(USE_ESP32) && defined(USE_SENSOR)
  publish_sensor_field(this->running_state_, new_state.raw_running_state);
  publish_sensor_field(this->error_code_, new_state.error_code);
  publish_sensor_field(this->running_step_, new_state.raw_running_step);
  publish_sensor_field(this->altitude_, new_state.altitude_m);
  publish_sensor_field(this->running_mode_, new_state.raw_operating_mode);
  publish_sensor_field(this->set_level_, new_state.manual_level);
  publish_sensor_field(this->set_temp_, new_state.target_temperature_c);
  publish_sensor_field(this->supply_voltage_, new_state.supply_voltage_v);
  publish_sensor_field(this->case_temp_, new_state.case_temperature_c);
  publish_sensor_field(this->cab_temp_, new_state.cabin_temperature_c);
  publish_timed_sensor_field(this->start_time_, new_state.start_time);
  publish_timed_sensor_field(this->auto_time_, new_state.auto_time);
  publish_timed_sensor_field(this->run_time_, new_state.run_time);
  publish_sensor_field(this->is_auto_, new_state.automatic_start_stop_enabled);
  publish_sensor_field(this->language_, new_state.language);
  publish_sensor_field(this->temp_offset_, new_state.temperature_offset_c);
  publish_sensor_field(this->tank_volume_, new_state.tank_volume);
  publish_sensor_field(this->oil_pump_type_, new_state.oil_pump_type);
  publish_sensor_field(this->rf433_on_off_, new_state.rf433_enabled);
  publish_sensor_field(this->temp_unit_, new_state.reported_temperature_unit);
  publish_sensor_field(this->altitude_unit_, new_state.reported_altitude_unit);
  publish_sensor_field(this->automatic_heating_, new_state.automatic_heating_enabled);
#endif
#if defined(USE_ESP32) && defined(USE_NUMBER)
  publish_number_field(this->power_level_number_, new_state.manual_level);
  publish_number_field(this->set_temp_number_, new_state.target_temperature_c);
  publish_number_field(this->temperature_offset_number_, new_state.temperature_offset_c);
  publish_number_field(this->startup_offset_number_, new_state.startup_offset);
  publish_number_field(this->shutdown_offset_number_, new_state.shutdown_offset);
#endif

#if defined(USE_ESP32) && defined(USE_SWITCH)
  if (this->power_switch_ != nullptr && new_state.power.valid &&
      this->power_switch_->state != new_state.power.value) {
    this->power_switch_->publish_state(new_state.power.value);
  }
  if (this->automatic_heating_switch_ != nullptr && new_state.automatic_heating_enabled.valid &&
      this->automatic_heating_switch_->state != new_state.automatic_heating_enabled.value) {
    this->automatic_heating_switch_->publish_state(new_state.automatic_heating_enabled.value);
  }
  if (this->high_altitude_switch_ != nullptr && new_state.high_altitude_enabled.valid &&
      this->high_altitude_switch_->state != new_state.high_altitude_enabled.value) {
    this->high_altitude_switch_->publish_state(new_state.high_altitude_enabled.value);
  }
#endif
  this->lifecycle_.mark_entities_published();
  this->availability_.mark_published();
}

EntityCommandResult DieselHeaterBLE::on_power_level_number(float value, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::MANUAL_LEVEL, value);
  if (admission != EntityCommandResult::QUEUED) {
    return this->dispatch_command_(admission, nullptr);
  }
  const CommandBatch batch = driver->manual_level(this->state_, this->passkey_, static_cast<uint8_t>(value));
  return this->dispatch_command_(admission, &batch, transaction_id);
}

EntityCommandResult DieselHeaterBLE::on_temp_number(float value, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::TEMPERATURE_C, value);
  if (admission != EntityCommandResult::QUEUED) {
    return this->dispatch_command_(admission, nullptr);
  }
  const CommandBatch batch = driver->temperature_c(this->state_, this->passkey_, value);
  return this->dispatch_command_(admission, &batch, transaction_id);
}

EntityCommandResult DieselHeaterBLE::on_temperature_offset_number(float value, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::TEMPERATURE_OFFSET_C, value);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->temperature_offset_c(this->state_, this->passkey_, value);
  // A fixed non-zero tag keeps this standalone entity operation visible to
  // the serialized delivery path. Its number state still changes only when a
  // later parsed heater response is published.
  const uint32_t tag = transaction_id == 0 ? kTemperatureOffsetDeliveryTag : transaction_id;
  return this->dispatch_command_(admission, &batch, tag);
}

EntityCommandResult DieselHeaterBLE::on_automatic_heating_switch(bool state, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  if (driver == nullptr) return EntityCommandResult::DRIVER_UNAVAILABLE;
  const EntityCommandResult admission = this->admit_command_(EntityOperation::AUTOMATIC_HEATING, state ? 1.0f : 0.0f);
  if (admission != EntityCommandResult::QUEUED) {
    return this->dispatch_command_(admission, nullptr);
  }
  const CommandBatch batch = driver->automatic_heating(this->state_, this->passkey_, state);
  return this->dispatch_command_(admission, &batch, transaction_id);
}

EntityCommandResult DieselHeaterBLE::on_startup_offset_number(float value, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::STARTUP_OFFSET, value);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->startup_offset(this->state_, this->passkey_, static_cast<uint8_t>(value));
  const uint32_t tag = transaction_id == 0 ? kStartupOffsetDeliveryTag : transaction_id;
  return this->dispatch_command_(admission, &batch, tag);
}

EntityCommandResult DieselHeaterBLE::on_shutdown_offset_number(float value, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::SHUTDOWN_OFFSET, value);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->shutdown_offset(this->state_, this->passkey_, static_cast<uint8_t>(value));
  const uint32_t tag = transaction_id == 0 ? kShutdownOffsetDeliveryTag : transaction_id;
  return this->dispatch_command_(admission, &batch, tag);
}

EntityCommandResult DieselHeaterBLE::on_high_altitude_switch(bool state, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::HIGH_ALTITUDE);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->high_altitude(this->state_, this->passkey_, state);
  const uint32_t tag = transaction_id == 0 ? kHighAltitudeDeliveryTag : transaction_id;
  return this->dispatch_command_(admission, &batch, tag);
}

EntityCommandResult DieselHeaterBLE::on_power_switch(bool state, uint32_t transaction_id) {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::POWER);
  if (admission != EntityCommandResult::QUEUED) {
    return this->dispatch_command_(admission, nullptr);
  }
  const CommandBatch batch = driver->power(this->state_, this->passkey_, state);
  return this->dispatch_command_(admission, &batch, transaction_id);
}

#if defined(USE_ESP32) && defined(USE_BUTTON)
EntityCommandResult DieselHeaterBLE::on_level_up_button_press() {
  if (!this->state_.manual_level.valid) {
    const EntityCommandResult admission = this->admit_command_(EntityOperation::MANUAL_LEVEL);
    return admission == EntityCommandResult::QUEUED ? EntityCommandResult::STATE_UNAVAILABLE : admission;
  }
  return this->on_power_level_number(static_cast<float>(this->state_.manual_level.value) + 1.0f);
}

EntityCommandResult DieselHeaterBLE::on_level_down_button_press() {
  if (!this->state_.manual_level.valid) {
    const EntityCommandResult admission = this->admit_command_(EntityOperation::MANUAL_LEVEL);
    return admission == EntityCommandResult::QUEUED ? EntityCommandResult::STATE_UNAVAILABLE : admission;
  }
  return this->on_power_level_number(static_cast<float>(this->state_.manual_level.value) - 1.0f);
}

EntityCommandResult DieselHeaterBLE::on_temp_up_button_press() {
  if (!this->state_.target_temperature_c.valid) {
    const EntityCommandResult admission = this->admit_command_(EntityOperation::TEMPERATURE_C);
    return admission == EntityCommandResult::QUEUED ? EntityCommandResult::STATE_UNAVAILABLE : admission;
  }
  return this->on_temp_number(this->state_.target_temperature_c.value + 1.0f);
}

EntityCommandResult DieselHeaterBLE::on_temp_down_button_press() {
  if (!this->state_.target_temperature_c.valid) {
    const EntityCommandResult admission = this->admit_command_(EntityOperation::TEMPERATURE_C);
    return admission == EntityCommandResult::QUEUED ? EntityCommandResult::STATE_UNAVAILABLE : admission;
  }
  return this->on_temp_number(this->state_.target_temperature_c.value - 1.0f);
}

EntityCommandResult DieselHeaterBLE::on_ventilation_button_press() {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::VENTILATION);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->ventilation(this->state_, this->passkey_);
  return this->dispatch_command_(admission, &batch, kAuxiliaryDeliveryTag);
}

EntityCommandResult DieselHeaterBLE::on_temp_unit_c_button_press() {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::TEMPERATURE_UNIT);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->temperature_unit(this->state_, this->passkey_, TemperatureUnit::CELSIUS);
  return this->dispatch_command_(admission, &batch, kAuxiliaryDeliveryTag);
}

EntityCommandResult DieselHeaterBLE::on_temp_unit_f_button_press() {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::TEMPERATURE_UNIT);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->temperature_unit(this->state_, this->passkey_, TemperatureUnit::FAHRENHEIT);
  return this->dispatch_command_(admission, &batch, kAuxiliaryDeliveryTag);
}

EntityCommandResult DieselHeaterBLE::on_altitude_unit_m_button_press() {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::ALTITUDE_UNIT);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->altitude_unit(this->state_, this->passkey_, AltitudeUnit::METRES);
  return this->dispatch_command_(admission, &batch, kAuxiliaryDeliveryTag);
}

EntityCommandResult DieselHeaterBLE::on_altitude_unit_ft_button_press() {
  const ProtocolDriver *driver = this->selection_.driver();
  const EntityCommandResult admission = this->admit_command_(EntityOperation::ALTITUDE_UNIT);
  if (admission != EntityCommandResult::QUEUED) return this->dispatch_command_(admission, nullptr);
  const CommandBatch batch = driver->altitude_unit(this->state_, this->passkey_, AltitudeUnit::IMPERIAL);
  return this->dispatch_command_(admission, &batch, kAuxiliaryDeliveryTag);
}
#endif

#if defined(USE_ESP32) && defined(USE_CLIMATE)
EntityCommandResult DieselHeaterBLE::admit_climate_strategy(ClimateStrategy strategy) const {
  return EntityControlPolicy::admit(this->lifecycle_, strategy);
}
#endif

}  // namespace diesel_heater_ble
}  // namespace esphome

#endif
