#include "ota_guard.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "OTA rollback needs CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE in the framework sdkconfig"
#endif

// Overrides the weak definition in the core's esp32-hal-misc.c. It must have
// C linkage: a C++ (mangled) definition would silently not override it, and
// the core would then mark every new firmware valid at startup.
extern "C" bool verifyRollbackLater() { return true; }

namespace ota_guard {

bool onTrial() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  // After a USB upload, boot_app0.bin gives app0 an otadata entry with seq 1
  // and state ESP_OTA_IMG_UNDEFINED (0xFFFFFFFF), or the lookup fails: either
  // way not PENDING_VERIFY, so a USB-flashed firmware never runs as a trial.
  if (!running || esp_ota_get_state_partition(running, &st) != ESP_OK) return false;
  return st == ESP_OTA_IMG_PENDING_VERIFY;
}

bool markValid() { return esp_ota_mark_app_valid_cancel_rollback() == ESP_OK; }

void rejectAndReboot() {
  // Marks this slot INVALID and reboots into the previous one. If the IDF
  // refuses (it checks that another bootable app exists), a plain restart
  // still rolls back: the bootloader aborts any PENDING_VERIFY entry.
  esp_ota_mark_app_invalid_rollback_and_reboot();
  esp_restart();
  for (;;) {
  }
}

const char *runningLabel() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  return running ? running->label : "?";
}

}  // namespace ota_guard
