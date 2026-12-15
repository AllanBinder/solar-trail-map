// LittleFS access for the map core and NVS persistence (view, compass
// calibration, display mode).
#pragma once

#include "app.h"
#include "compass_math.h"

class LfsHost : public ts::AppHost {
 public:
  bool begin();  // mount LittleFS (never formats: a bad image just means "no maps")
  bool mounted() const { return ok_; }
  int listFiles(const char *dir, const char *ext, char names[][ts::kNameLen], int max) override;
  ts::RandomAccessFile *openFile(const char *path) override;
  uint32_t usedBytes() const;
  uint32_t totalBytes() const;

 private:
  bool ok_ = false;
};

// LittleFS mount with a crash guard. CONFIG_LITTLEFS_ASSERTS is on in this
// framework, so a badly corrupted filesystem could assert (reset) inside the
// mount, on every boot. An RTC_NOINIT flag is set just before mounting and
// cleared after; if it is still set at the next mount attempt, that attempt
// is skipped (once) so the slate stays usable: no maps in normal mode, and
// update mode still offers firmware upload and Format.
namespace lfs_guard {
enum class Mount : uint8_t { Ok, Failed, SkippedAfterCrash };
Mount mount();
const char *label();  // LittleFS partition label ("spiffs")
}  // namespace lfs_guard

namespace nvs_store {
bool loadView(ts::SavedView &v);
void saveView(const ts::SavedView &v);
bool loadCalibration(ts::MagCalibration &c);
void saveCalibration(const ts::MagCalibration &c);
// Display mode byte (ts::DisplayMode: 0 Gray, 1 Fast B&W); -1 when never saved.
// ts::displayModeFromNvs() turns it into the mode to use.
int loadDisplayMode();
void saveDisplayMode(uint8_t mode);
// Map detail (1 = Low, 0 = High); -1 when never saved.
int loadMapDetail();
void saveMapDetail(uint8_t low);
}  // namespace nvs_store
