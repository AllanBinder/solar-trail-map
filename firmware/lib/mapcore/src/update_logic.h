// Hardware-independent parts of "update over WiFi": upload name and space
// rules, the firmware image sniffer, the device credential formatting, the
// saved WiFi network list, the e-paper redraw gate and the update-mode screen. The WiFi, web server,
// flash and OTA glue lives in src/update_mode.cpp; this file is shared with
// the host build so all of it is unit tested.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

namespace ts {

// ------------------------------------------------------------------ names
enum class UploadKind : uint8_t { Invalid, Map, Trail };

// A bare file name as uploaded ("hamlon.tpk"). Allowed: letters, digits,
// '-', '_', '.', not starting with '.', ending in .tpk (map pack, goes to
// /maps) or .gpx (trail file, goes to /trails), shorter than kNameLen (the
// app's name limit). Fills the absolute path ("/maps/hamlon.tpk").
UploadKind classifyUploadName(const char *name, char *pathOut, size_t pathLen);
// An absolute path that may be deleted: "/maps/<valid>.tpk" or
// "/trails/<valid>.gpx". Returns the kind (Invalid if not allowed).
UploadKind classifyFilePath(const char *path);
// Paths the web page may delete: any regular file directly inside /maps or
// /trails (also stray names copied there by uploadfs), nothing else.
bool isDeletablePath(const char *path);

// Checks on the first bytes of an upload, done before anything (in
// particular an old file being replaced) is deleted.
// TPK1 header (tools/FORMAT.md): magic, version 1, 256 px tiles, 2 bpp,
// compression 0 or 1, zooms in order, and an index that fits in the file.
// h holds at least kTpkCheckBytes bytes. Returns nullptr if plausible.
constexpr size_t kTpkCheckBytes = 16;
const char *tpkHeaderProblem(const uint8_t *h, uint32_t fileSize);
// GPX: "<gpx" somewhere in the first bytes (after the XML declaration and
// any comments). Used only before deleting an old trail file for replace.
bool looksLikeGpx(const uint8_t *p, size_t n);

// ------------------------------------------------------------------ space
// Bytes a file of `size` needs free on LittleFS before it is written: the
// file, about 1 % for LittleFS block pointers, and a fixed reserve.
uint32_t uploadNeedBytes(uint32_t size, uint32_t reserve);

// --------------------------------------------------------------- firmware
// Byte string that every firmware with WiFi update mode contains (it is this
// constant itself). Uploads without it are refused, so a build that cannot
// be updated over WiFi again (the diag build, another project) can never be
// flashed onto a sealed slate. The first byte must not appear again in it.
extern const char kOtaMarker[];

// Watches a firmware image as it streams in: ESP32-S3 app image header
// (magic 0xE9, chip id 9, SHA-256 appended) and the OTA marker anywhere in it.
class FirmwareSniffer {
 public:
  void reset();
  void feed(const uint8_t *p, size_t n);
  // Header bytes seen and they look like an ESP32-S3 app image.
  bool headerOk() const { return headerDone_ && headerOk_; }
  // A definite header problem is known (stop early).
  bool headerBad() const { return headerDone_ && !headerOk_; }
  bool markerFound() const { return markerFound_; }
  // Human readable reason the image is not acceptable, or nullptr if it is
  // (call when the whole image has been fed).
  const char *problem() const;

 private:
  uint8_t head_[24];
  size_t headLen_ = 0;
  bool headerDone_ = false, headerOk_ = false;
  const char *headerWhy_ = nullptr;
  size_t match_ = 0;
  bool markerFound_ = false;
};

// MD5 given as 32 hex digits (any case). Writes lower case + NUL to out.
bool parseMd5Hex(const char *in, char out[33]);

// ----------------------------------------------------------- credentials
// Hotspot name "trail-slate-XXXX" from the last two bytes of the base MAC.
void formatDeviceSsid(const uint8_t mac[6], char *out, size_t n);
// Device password (since 1.3.2): one plain lowercase 8-letter word from
// kDeviceWords, index = the first 8 bytes of a SHA-256 digest (big endian)
// modulo kDeviceWordCount. Needs n >= 9 (else out is set to "").
void pickDeviceWord(const uint8_t digest[32], char *out, size_t n);
// The word list (device_words.cpp): kDeviceWordCount words of exactly 8
// lowercase letters, sorted, concatenated without separators. Never edit it.
extern const char kDeviceWords[];
extern const int kDeviceWordCount;
constexpr size_t kDeviceWordLen = 8;

// --------------------------------------------------------- saved networks
// The networks update mode may join (README "Networks and login"). net[0] is
// the oldest; saving a sixth evicts it. Saving a name that is already there
// only replaces its password (it keeps its place). Passwords never leave the
// slate (the API lists names only).
constexpr int kMaxSavedNets = 5;
struct SavedNet {
  char ssid[33] = {0};
  char pass[64] = {0};
};
struct SavedNets {
  enum class Added : uint8_t { New, Replaced, EvictedOldest };
  SavedNet net[kMaxSavedNets];
  int count = 0;
  // Index of ssid (exact match), or -1.
  int find(const char *ssid) const;
  // Adds or updates. With EvictedOldest, evicted (if given) gets the name of
  // the network that was dropped. Call wifiCredsProblem() first.
  Added add(const char *ssid, const char *pass, char *evicted = nullptr, size_t evictedLen = 0);
  // False if no such name.
  bool forget(const char *ssid);
  void clear();
};
// nullptr if acceptable, else the error text: name 1 to 32 bytes, password
// empty (open network) or 8 to 63 characters.
const char *wifiCredsProblem(const char *ssid, const char *pass);
// 1.3.1 and older stored one network (keys "ssid", "pass"). Without the new
// format in the store (haveList false) that network becomes slot 1.
void migrateLegacyNet(SavedNets &nets, bool haveList, const char *legacySsid, const char *legacyPass);

// One network seen by a scan.
struct ScanHit {
  char ssid[33] = {0};
  int rssi = -127;
};
// Which saved networks to try, in order: the saved ones the scan saw,
// strongest signal first (hitIdx[i] = index of the strongest hit for it);
// if the scan saw none of them, every saved network in saved order
// (hitIdx[i] = -1). Returns how many are in order[].
int planJoinOrder(const SavedNets &nets, const ScanHit *hits, int nHits, int order[kMaxSavedNets],
                  int hitIdx[kMaxSavedNets]);
// Time for one join attempt from what is left of the budget: an even share,
// but at least minMs (or whatever is left, if less). The last attempt gets
// everything left.
uint32_t joinAttemptMs(uint32_t remainingMs, int attemptsLeft, uint32_t minMs);

// ------------------------------------------------------------ redraw gate
// Decides when the update-mode screen is redrawn. A new status text is shown
// at once; a progress-only change waits until minGapMs have passed since the
// last draw and the percentage moved by at least stepPct.
class UpdateRedrawGate {
 public:
  UpdateRedrawGate(uint32_t minGapMs, int stepPct) : gapMs_(minGapMs), step_(stepPct) {}
  // text: status without the percentage; pct: 0..100, or -1 for none.
  void set(const char *text, int pct, uint32_t now);
  bool due(uint32_t now) const;
  void drawn(uint32_t now);
  // The status line to draw now ("receiving firmware 43%").
  const char *line() const { return line_; }
  // Force a redraw (e.g. something else on the screen changed).
  void touch() { urgent_ = true; }

 private:
  uint32_t gapMs_;
  int step_;
  char text_[48] = {0};
  int pct_ = -1;
  char shownText_[48] = {0};
  int shownPct_ = -1;
  bool urgent_ = false;
  uint32_t lastDraw_ = 0;
  char line_[64] = {0};
};

// ------------------------------------------------------------- hold check
// "Both buttons held together for holdMs" (the trial's physical check that
// the buttons work). feed() with the debounced state of the two buttons;
// done() stays true once reached. A hold only counts after both buttons have
// been seen released since reset() (the trial screen being drawn), so a hold
// that began earlier, a pin stuck low or a stale state cannot complete it.
class HoldDetector {
 public:
  explicit HoldDetector(uint32_t holdMs) : holdMs_(holdMs) {}
  void reset() {
    holding_ = done_ = releaseSeen_ = false;
    since_ = 0;
  }
  bool releaseSeen() const { return releaseSeen_; }
  // Returns true when the hold has just been completed (once).
  bool feed(bool a, bool b, uint32_t now);
  bool done() const { return done_; }
  // 0..100 while both are held, else 0.
  int progressPct(uint32_t now) const;

 private:
  uint32_t holdMs_;
  bool holding_ = false, done_ = false, releaseSeen_ = false;
  uint32_t since_ = 0;
};

// ----------------------------------------------------------------- screen
struct UpdateScreenInfo {
  enum class Mode : uint8_t { Menu, Recovery, Trial };
  Mode mode = Mode::Menu;
  char version[24] = {0};
  char build[32] = {0};
  char ssid[33] = {0};        // own hotspot
  char password[20] = {0};    // device password, one 8-letter word (hotspot and page login)
  char user[16] = {0};        // page / curl user name
  char apUrl[32] = {0};       // "http://192.168.4.1", empty while starting
  char netSsid[33] = {0};     // joined network, empty if none
  char netUrl[32] = {0};      // "http://192.168.1.23"
  char mdnsUrl[40] = {0};     // "http://trail-slate.local"
  char netNote[64] = {0};     // e.g. "Could not join \"Home\": hotspot only"
  char fsNote[64] = {0};      // e.g. "Storage not mounted: firmware upload still works"
  bool armed = false;         // trial: UP + DOWN were held on the slate
  char status[64] = {0};      // UpdateRedrawGate::line()
  int minutesLeft = -1;       // trial: minutes until rollback; -1 hides it
  float battV = 0;
  int battPct = -1;
};

void renderUpdateScreen(Canvas &c, const UpdateScreenInfo &s);

}  // namespace ts
