#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include "freertos/queue.h"
#include <string>
#include "sonos_http.h"
#include "level.h"
#include "acceleration.h"
#include "press.h"
#include "needle.h"
#include "driver/usb_serial_jtag.h"

namespace playbar {
enum class Output { Unknown, Playbar, Mac, Other };

class Dial {
 public:
  bool dirty = true, send_mac = false;
  int volume = -1;

  // The YAML passes a string literal, valid for the lifetime of both tasks.
  void begin(const char *sonos_ip, bool mac_bridge) {
    host_ = sonos_ip;
    mac_bridge_ = mac_bridge;
    ready_ = xQueueCreate(1, sizeof(Connection *));
    if (!ready_) {
      ESP_LOGE("playbar", "Out of memory for Sonos connection");
      return;
    }
    // A slow background read must never hold up the first turn.
    const auto reader = xTaskCreate([](void *instance) {
      auto &self = *static_cast<Dial *>(instance);
      for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        Connection socket(self.host_);
        self.read_reply_.store(socket.connect(850) ? socket.exchange(-1) : -1);
      }
    }, "sonos_get", 8192, this, 2, &reader_);
    const auto writer = xTaskCreate([](void *instance) {
      static_cast<Dial *>(instance)->write_loop_();
    }, "sonos_set", 8192, this, 3, &writer_);
    const auto connector = xTaskCreate([](void *instance) {
      static_cast<Dial *>(instance)->connect_loop_();
    }, "sonos_tcp", 6144, this, 2, nullptr);
    if (reader != pdPASS || writer != pdPASS || connector != pdPASS)
      ESP_LOGE("playbar", "Could not start Sonos tasks");
  }

  // Prepare the next empty connection while the previous command is being
  // acknowledged. Only the writer ever transmits a command, in order.
  void connect_loop_() {
    for (;;) {
      if (!warm_.load()) {
        vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      auto socket = std::make_unique<Connection>(host_);
      if (!socket->connect(700)) {
        vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      Connection *ptr = socket.release();
      if (xQueueSend(ready_, &ptr, 0) != pdTRUE) {
        delete ptr;
        continue;
      }
      // The queue owns the socket until the writer or the timeout claims it.
      const uint32_t opened = millis();
      while (warm_.load() && millis() - opened < 6400 && uxQueueMessagesWaiting(ready_))
        vTaskDelay(pdMS_TO_TICKS(40));
      if (xQueueReceive(ready_, &ptr, 0) == pdTRUE) delete ptr;
    }
  }

  void write_loop_() {
    for (;;) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      const uint32_t started = millis();
      Connection *ptr = nullptr;
      xQueueReceive(ready_, &ptr, pdMS_TO_TICKS(850));
      std::unique_ptr<Connection> socket(ptr);
      // The target can change while connecting. Sample it just before sending.
      sent_ = desired_.load();
      const int result = socket && sent_ >= 0 && socket->idle() ? socket->exchange(sent_) : -1;
      elapsed_ = millis() - started;
      write_reply_.store(result);
    }
  }

  // The Mac reports its actual default output over USB on change and every 10 s.
  void output(char label, int level, uint32_t now) {
    const Output next = label == 'P' ? Output::Playbar : label == 'M' ? Output::Mac :
                        label == 'O' ? Output::Other : Output::Unknown;
    report_ = now;
    if (next != route_) {
      route_ = next;
      acceleration_.reset();
      face_.invalidate();
      pending_ = 0;
      switching_ = mac_hold_ = false;
      set_volume_(-1);
      dirty = true;
      poll_ = true;
      desired_ = -1;
      discard_read_ = reading_;
      bar_.leave();
      if (next == Output::Playbar && now - bar_.confirmed > 2400) bar_.shown = -1;
    }
    mac_level_ = level >= 0 && level <= 100 ? level : -1;
    if (route_ == Output::Mac) {
      if (!mac_hold_) set_volume_(mac_level_);
    }
    if (route_ == Output::Playbar && volume < 0 && !switching_)
      set_volume_(bar_.shown);
  }

  void read_usb_(uint32_t now) {
    char bytes[64];
    int size = usb_serial_jtag_read_bytes(bytes, sizeof(bytes), 0);
    for (int i = 0; i < size; ++i) {
      if (bytes[i] == '\n') {
        char label, extra;
        int level;
        if (sscanf(line_.c_str(), "PB1 %c %d%c", &label, &level, &extra) == 2)
          output(label, level, now);
        line_.clear();
      } else if (line_.size() < 32) line_ += bytes[i];
    }
  }

  void button(bool pressed, uint32_t now) {
    const auto event = press_.update(pressed, now);
    if (event == Press::Event::Double && request_switch(now)) {
      ESP_LOGI("audio_usb", "PB1 toggle");
    }
  }

  bool request_switch(uint32_t now) {
    if (!mac_bridge_ || !usb_serial_jtag_is_connected()) return false;
    if (switching_ || (route_ != Output::Playbar && route_ != Output::Mac)) return false;
    acceleration_.reset();
    pending_ = 0;
    switching_ = true;
    switched_ = now;
    return true;
  }

  void turn(int direction, uint32_t now) {
    if (switching_ || now - report_ > 25000) return;
    if (route_ != Output::Playbar && route_ != Output::Mac) return;
    dirty = true;
    // A turn buffered while reconnecting must never replay boosted steps.
    const bool live = volume >= 0 && (route_ == Output::Mac || bar_.recent(now));
    if (!live) acceleration_.reset();
    const int change = live ? acceleration_.step(direction, now) : direction;
    if (route_ == Output::Playbar) {
      bar_.turn(change, now);
      if (bar_.shown < 0) poll_ = true;
      if (bar_.target >= 0) discard_read_ = reading_;
      desired_ = bar_.target;
      set_volume_(bar_.shown);
      return;
    }
    if (route_ != Output::Mac || volume < 0) return;
    const int target = std::clamp(volume + change, 0, 100);
    if (target == volume) return;
    pending_ += target - volume;
    set_volume_(target);
    turned_ = now;
    mac_hold_ = route_ == Output::Mac;
  }

  // Optional Home Assistant readings are independent of the audio path.
  void room(bool ha, float temperature, float rh, bool unlocked) {
    if (unlocked_ != (ha && unlocked)) {
      unlocked_ = ha && unlocked;
      face_.invalidate();
      dirty = true;
    }
    const int temp = ha && std::isfinite(temperature) ? lroundf(temperature) : -999;
    const int humidity = ha && std::isfinite(rh) ? lroundf(rh) : -1;
    if (temp != temp_ || humidity != rh_) {
      face_.invalidate();
      temp_ = temp;
      rh_ = humidity;
      dirty = true;
    }
  }

  void tick(uint32_t now, bool wifi_ok) {
    if (wifi_connected_ && !wifi_ok) {
      // Cancel absolute targets on link loss. Keep subsequent turns as
      // unscaled deltas until a fresh speaker reading arrives.
      desired_ = -1;
      warm_ = false;
      discard_read_ = reading_;
      bar_.shown = bar_.target = -1;
      poll_ = true;
      if (route_ == Output::Playbar) acceleration_.reset();
    }
    wifi_connected_ = wifi_ok;

    send_mac = false;
    if (!mac_bridge_) {
      // A computer's USB data port can also just supply power.
      output('P', -1, now);
    } else {
      read_usb_(now);
      if (!usb_serial_jtag_is_connected() && now > 2000) output('P', -1, now);
      else if (now - report_ > 25000) output('U', -1, now);
    }
    if (switching_ && now - switched_ > 2000) {
      switching_ = false;
      poll_ = true;
    }
    if (route_ == Output::Mac && !switching_) {
      if (pending_ && now - mac_sent_ >= 75) {
        send_mac = true;
        pending_ = 0;
        mac_sent_ = now;
      }
      if (mac_hold_ && now - turned_ >= 650) {
        mac_hold_ = false;
        set_volume_(mac_level_);
      }
    }

    const int value = read_reply_.exchange(-2);
    if (value != -2) {
      reading_ = false;
      if (wifi_ok && !discard_read_) {
        polled_ = now;
        failed_ = value < 0;
        if (value != bar_.shown && value >= 0)
          ESP_LOGI("playbar", "speaker=%d", value);
        bar_.receive(-1, value, now);
      }
    }
    const int result = write_reply_.exchange(-2);
    if (result != -2) {
      writing_ = false;
      polled_ = now;
      ESP_LOGI("playbar", "target=%d result=%d elapsed=%u ms", sent_, result, unsigned(elapsed_));
      if (wifi_ok && sent_ >= 0) bar_.receive(sent_, result, now);
      failed_ = result < 0;
    }

    const bool unconfirmed = bar_.target >= 0;
    bar_.expire(now, writing_);
    if (unconfirmed && bar_.target < 0) poll_ = true;
    const bool active = route_ == Output::Playbar && !switching_;
    warm_ = active && wifi_ok && bar_.shown >= 0;
    desired_ = active && wifi_ok ? bar_.target : -1;
    if (route_ == Output::Playbar) set_volume_(bar_.shown);
    if (!wifi_ok || switching_ || writing_ || !reader_ || !writer_) return;
    if (bar_.target >= 0 && active) {
      if (now - dispatched_ < 65) return;
      dispatched_ = now;
      writing_ = true;
      discard_read_ = reading_;
      poll_ = false;
      xTaskNotifyGive(writer_);
    } else if ((active || route_ == Output::Unknown) && !reading_ &&
               (poll_ || now - polled_ >= (failed_ ? 850u : 2400u))) {
      poll_ = discard_read_ = false;
      reading_ = true;
      xTaskNotifyGive(reader_);
    }
  }

  template<typename Display, typename Font>
  void draw(Display &it, Font *ticks, Font *digits, Font *title, Font *room, Font *alert) {
    dirty = false;
    const char *label = route_ == Output::Other ? "Other" : volume < 0 ? "Loading" :
                        route_ == Output::Mac ? "MAC MINI" : "PLAYBAR";
    ESP_LOGI("dial", "Needle %s level=%d temperature=%d humidity=%d unlocked=%d",
             label, volume, temp_, rh_, unlocked_);
    face_.draw(it, ticks, digits, title, room, alert, label, volume, temp_, rh_, unlocked_);
  }

 private:
  void set_volume_(int value) {
    if (value != volume) dirty = true;
    volume = value;
  }

  const char *host_{};
  bool mac_bridge_{};
  std::string line_;
  Output route_{Output::Unknown};
  Needle face_;
  Press press_;
  Acceleration acceleration_;
  QueueHandle_t ready_{nullptr};
  TaskHandle_t reader_{nullptr}, writer_{nullptr};
  std::atomic<int> read_reply_{-2}, write_reply_{-2}, desired_{-1};
  std::atomic<bool> warm_{false};
  Level bar_;
  uint32_t dispatched_{}, elapsed_{}, polled_{}, report_{}, turned_{}, switched_{}, mac_sent_{};
  int pending_{}, sent_{-1}, mac_level_{-1}, temp_{-999}, rh_{-1};
  bool wifi_connected_{};
  bool unlocked_{}, failed_{}, switching_{}, reading_{}, writing_{}, discard_read_{}, mac_hold_{}, poll_{true};
};
}  // namespace playbar

inline playbar::Dial dial;
