// See qemu_board.h. Only compiled into the firmware when LAMP_QEMU is defined (qemu/ build).
#ifdef LAMP_QEMU
#include "qemu_board.h"

#include <Arduino.h>
#include <Network.h>
#include <stdio.h>

#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_event.h"
#include "esp_netif.h"

namespace qemu_board {
namespace {

volatile bool gotIp = false;
char ipText[16] = "0.0.0.0";
uint32_t lastFrameMs = 0;
bool framePrinted = false;

void onGotIp(void*, esp_event_base_t, int32_t, void* data) {
  const auto* ev = static_cast<const ip_event_got_ip_t*>(data);
  snprintf(ipText, sizeof(ipText), IPSTR, IP2STR(&ev->ip_info.ip));
  gotIp = true;
}

}  // namespace

bool networkBegin() {
  // Network.begin() sets up esp_netif and the default event loop, as WiFi.begin() would.
  if (!Network.begin()) return false;
  esp_netif_config_t netifConfig = ESP_NETIF_DEFAULT_ETH();
  esp_netif_t* netif = esp_netif_new(&netifConfig);
  if (netif == nullptr) return false;

  eth_mac_config_t macConfig = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t phyConfig = ETH_PHY_DEFAULT_CONFIG();
  phyConfig.autonego_timeout_ms = 100;  // the emulated PHY answers at once
  esp_eth_mac_t* mac = esp_eth_mac_new_openeth(&macConfig);
  esp_eth_phy_t* phy = esp_eth_phy_new_generic(&phyConfig);
  if (mac == nullptr || phy == nullptr) return false;

  esp_eth_config_t ethConfig = ETH_DEFAULT_CONFIG(mac, phy);
  esp_eth_handle_t eth = nullptr;
  if (esp_eth_driver_install(&ethConfig, &eth) != ESP_OK) return false;
  if (esp_netif_attach(netif, esp_eth_new_netif_glue(eth)) != ESP_OK) return false;
  if (esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, onGotIp, nullptr) != ESP_OK) return false;
  return esp_eth_start(eth) == ESP_OK;
}

bool networkUp() { return gotIp; }

const char* localIp() { return ipText; }

void reportFrame(uint32_t nowMs, const lamp::Rgb* frame, size_t n) {
  if (framePrinted && nowMs - lastFrameMs < kFrameReportMs) return;
  framePrinted = true;
  lastFrameMs = nowMs;
  char line[16 + lamp::kMaxLeds * 6 + 1];
  int k = snprintf(line, sizeof(line), "F %lu ", static_cast<unsigned long>(nowMs));
  for (size_t i = 0; i < n && k > 0 && static_cast<size_t>(k) + 7 < sizeof(line); ++i) {
    k += snprintf(line + k, sizeof(line) - static_cast<size_t>(k), "%02x%02x%02x", frame[i].r, frame[i].g, frame[i].b);
  }
  Serial.println(line);
}

void reportRequest(const char* method, const char* path, int status) {
  Serial.printf("R %lu %s %s %d\n", static_cast<unsigned long>(millis()), method, path, status);
}

}  // namespace qemu_board
#endif  // LAMP_QEMU
