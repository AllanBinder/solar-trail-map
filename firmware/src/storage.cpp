#include "storage.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_attr.h>
#include <Preferences.h>
#include <string.h>

namespace {

class LfsFile : public ts::RandomAccessFile {
 public:
  explicit LfsFile(fs::File f) : f_(f), size_((uint32_t)f.size()) {}
  ~LfsFile() override { f_.close(); }
  uint32_t size() const override { return size_; }
  bool readAt(uint32_t off, void *dst, uint32_t n) override {
    if ((uint64_t)off + n > size_) return false;
    if (pos_ != off && !f_.seek(off)) return false;
    size_t got = f_.read((uint8_t *)dst, n);
    pos_ = off + (uint32_t)got;
    return got == n;
  }

 private:
  fs::File f_;
  uint32_t size_;
  uint32_t pos_ = 0;
};

const char *kNs = "tslate";
const uint32_t kViewMagic = 0x54535631;  // "TSV1"
const uint32_t kCalMagic = 0x54534331;   // "TSC1"

struct ViewBlob {
  uint32_t magic;
  ts::SavedView v;
};
struct CalBlob {
  uint32_t magic;
  ts::MagCalibration c;
};

}  // namespace

namespace lfs_guard {
namespace {
// Not initialised on any reset (survives a panic or watchdog reset), random
// after power-on: a 32-bit magic makes a false "crashed" reading negligible.
RTC_NOINIT_ATTR uint32_t mountInProgress;
const uint32_t kMountMagic = 0x4C46534Du;  // "LFSM"
}  // namespace

const char *label() { return "spiffs"; }  // the partition label (see partitions.csv)

Mount mount() {
  if (mountInProgress == kMountMagic) {
    mountInProgress = 0;  // skip once; the next attempt mounts again
    return Mount::SkippedAfterCrash;
  }
  mountInProgress = kMountMagic;
  bool ok = LittleFS.begin(false, "/littlefs", 10, label());
  mountInProgress = 0;
  return ok ? Mount::Ok : Mount::Failed;
}
}  // namespace lfs_guard

bool LfsHost::begin() {
  lfs_guard::Mount m = lfs_guard::mount();
  if (m == lfs_guard::Mount::SkippedAfterCrash)
    Serial.println("LittleFS mount skipped: the last mount attempt crashed (Menu > Update over WiFi > Format)");
  ok_ = m == lfs_guard::Mount::Ok;
  return ok_;
}

int LfsHost::listFiles(const char *dir, const char *ext, char names[][ts::kNameLen], int max) {
  if (!ok_) return 0;
  File d = LittleFS.open(dir);
  if (!d || !d.isDirectory()) return 0;
  int n = 0;
  size_t el = strlen(ext);
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (f.isDirectory()) continue;
    const char *name = f.name();
    const char *slash = strrchr(name, '/');
    if (slash) name = slash + 1;
    size_t l = strlen(name);
    if (l > el && l < (size_t)ts::kNameLen && !strcmp(name + l - el, ext) && n < max) {
      strncpy(names[n], name, ts::kNameLen - 1);
      names[n][ts::kNameLen - 1] = 0;
      n++;
    }
  }
  return n;
}

ts::RandomAccessFile *LfsHost::openFile(const char *path) {
  if (!ok_) return nullptr;
  File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory()) return nullptr;
  return new LfsFile(f);
}

uint32_t LfsHost::usedBytes() const { return ok_ ? (uint32_t)LittleFS.usedBytes() : 0; }
uint32_t LfsHost::totalBytes() const { return ok_ ? (uint32_t)LittleFS.totalBytes() : 0; }

namespace nvs_store {

bool loadView(ts::SavedView &v) {
  Preferences p;
  if (!p.begin(kNs, true)) return false;
  ViewBlob b;
  bool ok = p.getBytes("view", &b, sizeof(b)) == sizeof(b) && b.magic == kViewMagic && b.v.valid;
  p.end();
  if (ok) v = b.v;
  return ok;
}

void saveView(const ts::SavedView &v) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  ViewBlob b{kViewMagic, v};
  ViewBlob old;
  // Skip identical writes (flash wear).
  if (p.getBytes("view", &old, sizeof(old)) != sizeof(old) || memcmp(&old, &b, sizeof(b)) != 0)
    p.putBytes("view", &b, sizeof(b));
  p.end();
}

bool loadCalibration(ts::MagCalibration &c) {
  Preferences p;
  if (!p.begin(kNs, true)) return false;
  CalBlob b;
  bool ok = p.getBytes("cal", &b, sizeof(b)) == sizeof(b) && b.magic == kCalMagic && b.c.valid;
  p.end();
  if (ok) c = b.c;
  return ok;
}

void saveCalibration(const ts::MagCalibration &c) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  CalBlob b{kCalMagic, c};
  p.putBytes("cal", &b, sizeof(b));
  p.end();
}

int loadDisplayMode() {
  Preferences p;
  if (!p.begin(kNs, true)) return -1;
  int v = p.isKey("disp") ? (int)p.getUChar("disp", 0xFF) : -1;
  p.end();
  return v;
}

void saveDisplayMode(uint8_t mode) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  if (!p.isKey("disp") || p.getUChar("disp", 0xFF) != mode) p.putUChar("disp", mode);
  p.end();
}

int loadMapDetail() {
  Preferences p;
  if (!p.begin(kNs, true)) return -1;
  int v = p.isKey("detl") ? (int)p.getUChar("detl", 1) : -1;
  p.end();
  return v;
}

void saveMapDetail(uint8_t low) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  if (!p.isKey("detl") || p.getUChar("detl", 0xFF) != low) p.putUChar("detl", low);
  p.end();
}

}  // namespace nvs_store
