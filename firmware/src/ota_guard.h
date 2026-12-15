// OTA rollback guard: a firmware written over WiFi boots "on trial" and is
// only kept once it has proved that update mode still works on it: WiFi and
// the password (the confirm request) and the buttons (UP + DOWN held on the
// trial screen, which arms the confirm).
//
// How rollback works on this build (traced in the installed framework,
// framework-arduinoespressif32 3.20017 = Arduino core 2.0.17 / ESP-IDF 4.4):
//
//  1. Update.end() calls esp_ota_set_boot_partition(), which runs
//     esp_image_verify() on the new slot (checksum + appended SHA-256) and
//     then writes its otadata entry with ota_state = ESP_OTA_IMG_NEW, because
//     the framework's sdkconfig has CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=1
//     (libapp_update.a stores 0 = NEW before rewrite_ota_seq()).
//  2. On the next boot the second-stage bootloader (bootloader_qio_80m, built
//     with the same sdkconfig) turns NEW into ESP_OTA_IMG_PENDING_VERIFY and
//     boots it. On every later boot, bootloader_utility_get_selected_boot_
//     partition() first rewrites any entry still in PENDING_VERIFY to
//     ESP_OTA_IMG_ABORTED, then boots the newest entry that is not
//     ABORTED/INVALID, i.e. the previous firmware.
//  3. The Arduino core's initArduino() would normally call
//     esp_ota_mark_app_valid_cancel_rollback() at startup when the running
//     app is PENDING_VERIFY, unless the weak C function verifyRollbackLater()
//     returns true. ota_guard.cpp overrides it (extern "C") to return true,
//     so the new firmware stays PENDING_VERIFY until markValid() is called.
//
// So any reset before markValid() (crash, panic, task watchdog, brownout,
// power loss, explicit restart) boots the previous firmware again.
#pragma once

namespace ota_guard {
// True if the running firmware was just written over WiFi and has not been
// confirmed yet (otadata state PENDING_VERIFY).
bool onTrial();
// Keep the running firmware (cancels the rollback). True on success.
bool markValid();
// Reject the running trial firmware and reboot into the previous one. Does
// not return.
[[noreturn]] void rejectAndReboot();
// Label of the running app partition ("ota_0" / "ota_1").
const char *runningLabel();
}  // namespace ota_guard
