#pragma once

#include <cstdio>
#include <string_view>
#include "esp_transport_tcp.h"

namespace playbar {

inline int volume_from_reply(std::string_view xml) {
  const std::string_view open = "<CurrentVolume>";
  const std::string_view close = "</CurrentVolume>";
  const auto pos = xml.find(open);
  if (pos == std::string_view::npos) return -1;
  xml.remove_prefix(pos + open.size());
  const auto digits = xml.find(close);
  if (digits == 0 || digits > 3) return -1;
  int volume = 0;
  for (char c : xml.substr(0, digits)) {
    if (c < '0' || c > '9') return -1;
    volume = volume * 10 + (c - '0');
  }
  return volume <= 100 ? volume : -1;
}

// The Playbar closes each HTTP connection after one request. A connection
// waiting for a turn contains no command and carries no volume data.
class Connection {
 public:
  explicit Connection(const char *host) : host_(host) {}
  Connection(const Connection &) = delete;
  Connection &operator=(const Connection &) = delete;
  ~Connection() {
    if (tcp_) {
      esp_transport_close(tcp_);
      esp_transport_destroy(tcp_);
    }
  }

  bool connect(int timeout_ms) {
    return tcp_ && esp_transport_connect(tcp_, host_, 1400, timeout_ms) == 0;
  }

  bool idle() const { return tcp_ && esp_transport_poll_read(tcp_, 0) == 0; }

  // An absolute destination means a lost acknowledgement cannot duplicate
  // a step. A negative target reads the current volume.
  int exchange(int target) {
    if (target < -1 || target > 100) return -1;
    const bool setting = target >= 0;
    constexpr auto service = "urn:schemas-upnp-org:service:RenderingControl:1";
    const char *action = setting ? "SetVolume" : "GetVolume";
    char soap_action[96], adjustment[48] = {}, buffer[768];
    std::snprintf(soap_action, sizeof(soap_action), "\"%s#%s\"", service, action);
    if (setting)
      std::snprintf(adjustment, sizeof(adjustment), "<DesiredVolume>%d</DesiredVolume>", target);
    const int size = std::snprintf(
        buffer, sizeof(buffer),
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body><u:%s xmlns:u=\"%s\"><InstanceID>0</InstanceID>"
        "<Channel>Master</Channel>%s</u:%s></s:Body></s:Envelope>",
        action, service, adjustment, action);
    if (size <= 0 || size >= static_cast<int>(sizeof(buffer))) return -1;

    char wire[1280];
    const int length = std::snprintf(wire, sizeof(wire),
        "POST /MediaRenderer/RenderingControl/Control HTTP/1.1\r\n"
        "Host: %s:1400\r\nConnection: close\r\n"
        "Content-Type: text/xml; charset=\"utf-8\"\r\n"
        "SOAPACTION: %s\r\nContent-Length: %d\r\n\r\n%s", host_, soap_action, size, buffer);
    if (length <= 0 || length >= static_cast<int>(sizeof(wire)) ||
        esp_transport_write(tcp_, wire, length, 300) != length) return -1;

    int used = 0;
    const uint32_t start = millis();
    while (used < static_cast<int>(sizeof(wire))) {
      const uint32_t elapsed = millis() - start;
      const uint32_t timeout = setting ? 850 : 1050;
      if (elapsed >= timeout) break;
      const int n = esp_transport_read(tcp_, wire + used, sizeof(wire) - used, timeout - elapsed);
      if (n <= 0) break;
      used += n;
      const std::string_view response(wire, used);
      const auto split = response.find("\r\n\r\n");
      if (split == std::string_view::npos) continue;
      if (response.substr(0, 13) != "HTTP/1.1 200 " && response.substr(0, 13) != "HTTP/1.0 200 ")
        return -1;
      const auto xml = response.substr(split + 4);
      if (setting && xml.find("SetVolumeResponse") != std::string_view::npos) return target;
      if (!setting && xml.find("</CurrentVolume>") != std::string_view::npos) return volume_from_reply(xml);
    }
    return -1;
  }

 private:
  const char *host_;
  esp_transport_handle_t tcp_{esp_transport_tcp_init()};
};

}  // namespace playbar
