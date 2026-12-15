#include "device_id.h"

#include <esp_efuse.h>
#include <esp_efuse_table.h>
#include <esp_system.h>
#include <mbedtls/sha256.h>
#include <string.h>

#include "update_logic.h"

namespace device_id {

namespace {
void baseMac(uint8_t mac[6]) {
  memset(mac, 0, 6);
  esp_efuse_mac_get_default(mac);  // factory MAC from eFuse, no WiFi needed
}
}  // namespace

void ssid(char *out, size_t n) {
  uint8_t mac[6];
  baseMac(mac);
  ts::formatDeviceSsid(mac, out, n);
}

void password(char *out, size_t n) {
  static const char kLabel[] = "trail-slate wifi word v2";
  uint8_t mac[6];
  baseMac(mac);
  uint8_t uid[16] = {0};
  // If this field were unprogrammed it reads as zeros; the MAC still makes
  // the password unique per chip.
  esp_efuse_read_field_blob(ESP_EFUSE_OPTIONAL_UNIQUE_ID, uid, sizeof(uid) * 8);
  uint8_t msg[sizeof(kLabel) - 1 + 6 + 16];
  memcpy(msg, kLabel, sizeof(kLabel) - 1);
  memcpy(msg + sizeof(kLabel) - 1, mac, 6);
  memcpy(msg + sizeof(kLabel) - 1 + 6, uid, 16);
  uint8_t digest[32];
  mbedtls_sha256_ret(msg, sizeof(msg), digest, 0);
  ts::pickDeviceWord(digest, out, n);
}

}  // namespace device_id
