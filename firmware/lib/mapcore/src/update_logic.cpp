#include "update_logic.h"

#include <stdio.h>
#include <string.h>

#include "fonts.h"
#include "ts_config.h"

namespace ts {

namespace {
constexpr int kMaxName = 32;  // same as kNameLen in app.h (names are < 32 chars)

bool nameCharOk(char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' ||
         ch == '_' || ch == '.';
}

bool endsWith(const char *s, size_t l, const char *ext) {
  size_t el = strlen(ext);
  return l > el && !strcmp(s + l - el, ext);
}

UploadKind classifyBareName(const char *name) {
  if (!name) return UploadKind::Invalid;
  size_t l = strlen(name);
  if (l < 5 || l >= (size_t)kMaxName || name[0] == '.') return UploadKind::Invalid;
  for (size_t i = 0; i < l; i++)
    if (!nameCharOk(name[i])) return UploadKind::Invalid;
  if (endsWith(name, l, ".tpk")) return UploadKind::Map;
  if (endsWith(name, l, ".gpx")) return UploadKind::Trail;
  return UploadKind::Invalid;
}
}  // namespace

UploadKind classifyUploadName(const char *name, char *pathOut, size_t pathLen) {
  UploadKind k = classifyBareName(name);
  if (k == UploadKind::Invalid) return k;
  int n = snprintf(pathOut, pathLen, "%s/%s", k == UploadKind::Map ? TS_MAPS_DIR : TS_TRAILS_DIR, name);
  if (n < 0 || (size_t)n >= pathLen) return UploadKind::Invalid;
  return k;
}

UploadKind classifyFilePath(const char *path) {
  if (!path) return UploadKind::Invalid;
  const size_t ml = strlen(TS_MAPS_DIR), tl = strlen(TS_TRAILS_DIR);
  if (!strncmp(path, TS_MAPS_DIR "/", ml + 1)) {
    return classifyBareName(path + ml + 1) == UploadKind::Map ? UploadKind::Map : UploadKind::Invalid;
  }
  if (!strncmp(path, TS_TRAILS_DIR "/", tl + 1)) {
    return classifyBareName(path + tl + 1) == UploadKind::Trail ? UploadKind::Trail : UploadKind::Invalid;
  }
  return UploadKind::Invalid;
}

bool isDeletablePath(const char *path) {
  if (!path) return false;
  const char *rest = nullptr;
  const size_t ml = strlen(TS_MAPS_DIR), tl = strlen(TS_TRAILS_DIR);
  if (!strncmp(path, TS_MAPS_DIR "/", ml + 1)) rest = path + ml + 1;
  else if (!strncmp(path, TS_TRAILS_DIR "/", tl + 1)) rest = path + tl + 1;
  if (!rest || !rest[0] || strchr(rest, '/') || strchr(rest, '\\') || strlen(path) >= 64) return false;
  return strcmp(rest, ".") != 0 && strcmp(rest, "..") != 0;
}

const char *tpkHeaderProblem(const uint8_t *h, uint32_t fileSize) {
  if (memcmp(h, "TPK1", 4) != 0) return "not a map pack (a .tpk file starts with TPK1)";
  const uint16_t version = (uint16_t)(h[4] | (h[5] << 8));
  if (version != 1) return "unsupported map pack version";
  if (h[6] != 8 || h[7] != 2) return "map pack is not 256 px tiles at 2 bits per pixel";
  if (h[8] > 1) return "unknown map pack compression";
  if (h[9] > h[10] || h[10] > 30) return "bad zoom range in the map pack header";
  const uint32_t tiles = (uint32_t)h[12] | ((uint32_t)h[13] << 8) | ((uint32_t)h[14] << 16) | ((uint32_t)h[15] << 24);
  if (tiles == 0) return "map pack has no tiles";
  if (32ULL + 16ULL * tiles > fileSize) return "map pack is shorter than its own index (truncated file?)";
  return nullptr;
}

bool looksLikeGpx(const uint8_t *p, size_t n) {
  for (size_t i = 0; i + 4 <= n; i++)
    if (p[i] == '<' && p[i + 1] == 'g' && p[i + 2] == 'p' && p[i + 3] == 'x') return true;
  return false;
}

uint32_t uploadNeedBytes(uint32_t size, uint32_t reserve) {
  // LittleFS keeps a few pointers per 4 KB block for files over one block;
  // size / 128 is a generous allowance for that.
  uint64_t need = (uint64_t)size + size / 128 + reserve;
  return need > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)need;
}

// ------------------------------------------------------------ firmware
// The marker starts with \x01, which does not appear again, so the simple
// "restart on mismatch" matcher below cannot miss an overlapping match.
extern const char kOtaMarker[] = "\x01TRAIL-SLATE-WIFI-UPDATE-V1";

void FirmwareSniffer::reset() { *this = FirmwareSniffer(); }

void FirmwareSniffer::feed(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const uint8_t b = p[i];
    if (!headerDone_) {
      head_[headLen_++] = b;
      if (headLen_ == sizeof(head_)) {
        headerDone_ = true;
        // esp_image_header_t: magic at 0, chip_id (uint16 LE) at 12,
        // hash_appended at 23.
        const uint16_t chip = (uint16_t)(head_[12] | (head_[13] << 8));
        if (head_[0] != 0xE9) headerWhy_ = "not an ESP32 firmware image (bad magic byte)";
        else if (chip != 9) headerWhy_ = "firmware is for a different chip (not ESP32-S3)";
        else if (head_[23] != 1) headerWhy_ = "firmware image has no SHA-256 digest";
        headerOk_ = headerWhy_ == nullptr;
      }
    }
    if (!markerFound_) {
      const size_t ml = sizeof(kOtaMarker) - 1;
      if ((char)b == kOtaMarker[match_]) {
        if (++match_ == ml) markerFound_ = true;
      } else {
        match_ = (char)b == kOtaMarker[0] ? 1 : 0;
      }
    }
  }
}

const char *FirmwareSniffer::problem() const {
  if (!headerDone_) return "firmware image too short";
  if (!headerOk_) return headerWhy_;
  if (!markerFound_) return "not a Trail Slate firmware with WiFi update (marker missing); refusing it";
  return nullptr;
}

bool parseMd5Hex(const char *in, char out[33]) {
  if (!in || strlen(in) != 32) return false;
  for (int i = 0; i < 32; i++) {
    char ch = in[i];
    if (ch >= 'A' && ch <= 'F') ch = (char)(ch - 'A' + 'a');
    if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return false;
    out[i] = ch;
  }
  out[32] = 0;
  return true;
}

// --------------------------------------------------------- credentials
void formatDeviceSsid(const uint8_t mac[6], char *out, size_t n) {
  snprintf(out, n, "trail-slate-%02X%02X", mac[4], mac[5]);
}

void pickDeviceWord(const uint8_t digest[32], char *out, size_t n) {
  if (n < kDeviceWordLen + 1) {
    if (n) out[0] = 0;
    return;
  }
  uint64_t bits = 0;
  for (int i = 0; i < 8; i++) bits = (bits << 8) | digest[i];
  const size_t idx = (size_t)(bits % (uint64_t)kDeviceWordCount);
  memcpy(out, kDeviceWords + idx * kDeviceWordLen, kDeviceWordLen);
  out[kDeviceWordLen] = 0;
}

// ------------------------------------------------------ saved networks
int SavedNets::find(const char *ssid) const {
  for (int i = 0; i < count; i++)
    if (!strcmp(net[i].ssid, ssid)) return i;
  return -1;
}

SavedNets::Added SavedNets::add(const char *ssid, const char *pass, char *evicted, size_t evictedLen) {
  if (evicted && evictedLen) evicted[0] = 0;
  const int at = find(ssid);
  if (at >= 0) {
    snprintf(net[at].pass, sizeof(net[at].pass), "%s", pass);
    return Added::Replaced;
  }
  Added r = Added::New;
  if (count >= kMaxSavedNets) {
    if (evicted && evictedLen) snprintf(evicted, evictedLen, "%s", net[0].ssid);
    for (int i = 1; i < count; i++) net[i - 1] = net[i];
    count = kMaxSavedNets - 1;
    r = Added::EvictedOldest;
  }
  net[count] = SavedNet();
  snprintf(net[count].ssid, sizeof(net[count].ssid), "%s", ssid);
  snprintf(net[count].pass, sizeof(net[count].pass), "%s", pass);
  count++;
  return r;
}

bool SavedNets::forget(const char *ssid) {
  const int at = find(ssid);
  if (at < 0) return false;
  for (int i = at + 1; i < count; i++) net[i - 1] = net[i];
  count--;
  net[count] = SavedNet();
  return true;
}

void SavedNets::clear() {
  for (auto &n : net) n = SavedNet();
  count = 0;
}

const char *wifiCredsProblem(const char *ssid, const char *pass) {
  const size_t sl = ssid ? strlen(ssid) : 0, pl = pass ? strlen(pass) : 0;
  if (sl < 1 || sl > 32) return "network name must be 1 to 32 characters";
  if (pl != 0 && (pl < 8 || pl > 63)) return "WiFi password must be empty (open network) or 8 to 63 characters";
  return nullptr;
}

void migrateLegacyNet(SavedNets &nets, bool haveList, const char *legacySsid, const char *legacyPass) {
  if (haveList || !legacySsid || !legacySsid[0]) return;
  if (wifiCredsProblem(legacySsid, legacyPass ? legacyPass : "")) return;
  nets.clear();
  nets.add(legacySsid, legacyPass ? legacyPass : "");
}

int planJoinOrder(const SavedNets &nets, const ScanHit *hits, int nHits, int order[kMaxSavedNets],
                  int hitIdx[kMaxSavedNets]) {
  int n = 0;
  int rssi[kMaxSavedNets];
  for (int i = 0; i < nets.count; i++) {
    int best = -1;
    for (int h = 0; h < nHits; h++)
      if (!strcmp(hits[h].ssid, nets.net[i].ssid) && (best < 0 || hits[h].rssi > hits[best].rssi)) best = h;
    if (best < 0) continue;
    // Insert by signal, strongest first; equal signals keep saved order.
    int at = n;
    while (at > 0 && rssi[at - 1] < hits[best].rssi) {
      order[at] = order[at - 1];
      hitIdx[at] = hitIdx[at - 1];
      rssi[at] = rssi[at - 1];
      at--;
    }
    order[at] = i;
    hitIdx[at] = best;
    rssi[at] = hits[best].rssi;
    n++;
  }
  if (n) return n;
  for (int i = 0; i < nets.count; i++) {
    order[i] = i;
    hitIdx[i] = -1;
  }
  return nets.count;
}

uint32_t joinAttemptMs(uint32_t remainingMs, int attemptsLeft, uint32_t minMs) {
  if (attemptsLeft <= 1) return remainingMs;
  uint32_t share = remainingMs / (uint32_t)attemptsLeft;
  if (share < minMs) share = minMs;
  return share < remainingMs ? share : remainingMs;
}

// --------------------------------------------------------- redraw gate
void UpdateRedrawGate::set(const char *text, int pct, uint32_t now) {
  (void)now;
  snprintf(text_, sizeof(text_), "%s", text ? text : "");
  pct_ = pct;
  if (strcmp(text_, shownText_) != 0 || (pct_ < 0) != (shownPct_ < 0)) urgent_ = true;
  if (pct_ >= 0) snprintf(line_, sizeof(line_), "%s %d%%", text_, pct_);
  else snprintf(line_, sizeof(line_), "%s", text_);
}

bool UpdateRedrawGate::due(uint32_t now) const {
  if (urgent_) return true;
  if (pct_ < 0 || pct_ == shownPct_) return false;
  int d = pct_ - shownPct_;
  if (d < 0) d = -d;
  return now - lastDraw_ >= gapMs_ && d >= step_;
}

void UpdateRedrawGate::drawn(uint32_t now) {
  snprintf(shownText_, sizeof(shownText_), "%s", text_);
  shownPct_ = pct_;
  urgent_ = false;
  lastDraw_ = now;
}

// ---------------------------------------------------------- hold check
bool HoldDetector::feed(bool a, bool b, uint32_t now) {
  if (done_) return false;
  if (!releaseSeen_) {
    releaseSeen_ = !a && !b;
    return false;
  }
  if (!(a && b)) {
    holding_ = false;
    return false;
  }
  if (!holding_) {
    holding_ = true;
    since_ = now;
  }
  if (now - since_ >= holdMs_) {
    done_ = true;
    return true;
  }
  return false;
}

int HoldDetector::progressPct(uint32_t now) const {
  if (done_) return 100;
  if (!holding_ || !holdMs_) return 0;
  uint32_t d = now - since_;
  return d >= holdMs_ ? 100 : (int)(d * 100 / holdMs_);
}

// -------------------------------------------------------------- screen
void renderUpdateScreen(Canvas &c, const UpdateScreenInfo &s) {
  c.clear(kWhite);
  const char *title = s.mode == UpdateScreenInfo::Mode::Trial      ? "New firmware on trial"
                      : s.mode == UpdateScreenInfo::Mode::Recovery ? "Recovery: update over WiFi"
                                                                   : "Update over WiFi";
  c.text(kFontLarge, 24, 40, title, kBlack);
  char line[192];
  snprintf(line, sizeof(line), "Firmware %s, built %s", s.version, s.build);
  c.text(kFontSmall, c.width() - 24 - Canvas::textWidth(kFontSmall, line), 38, line, kBlack);
  c.fillRect(24, 50, c.width() - 48, 2, kBlack);

  // Label column + big value column: what to type, readable at arm's length.
  const int lx = 24, vx = 250;
  int y = 92;
  auto row = [&](const char *label, const char *value) {
    c.text(kFontBold, lx, y, label, kBlack);
    c.text(kFontLarge, vx, y, value, kBlack);
    y += 36;
  };
  row("1. Join WiFi network", s.ssid);
  row("   Password", s.password);
  row("2. Open in a browser", s.apUrl[0] ? s.apUrl : "(starting...)");
  snprintf(line, sizeof(line), "%s / %s", s.user, s.password);
  row("   Page login", line);

  if (s.netSsid[0]) {
    snprintf(line, sizeof(line), "Also on WiFi \"%s\":  %s   or   %s", s.netSsid, s.netUrl, s.mdnsUrl);
    c.text(kFontBold, lx, y, line, kBlack);
    y += 28;
  }
  if (s.netNote[0]) {
    c.text(kFontSmall, lx, y, s.netNote, kBlack);
    y += 26;
  }
  if (s.fsNote[0]) {
    c.text(kFontSmall, lx, y, s.fsNote, kBlack);
    y += 26;
  }

  // Status box.
  y += 6;
  c.rect(lx, y, c.width() - 48, 46, kBlack, 2);
  snprintf(line, sizeof(line), "Status: %s", s.status[0] ? s.status : "starting");
  c.text(kFontLarge, lx + 14, y + 31, line, kBlack);
  y += 46 + 30;

  if (s.mode == UpdateScreenInfo::Mode::Trial) {
    if (!s.armed) {
      c.text(kFontLarge, lx, y, "To keep it: let go, then hold UP + DOWN for 2 s,", kBlack);
      y += 28;
      c.text(kFontBold, lx, y, "then press \"Keep this firmware\" on the page (or run the helper's confirm).", kBlack);
    } else {
      c.text(kFontLarge, lx, y, "Buttons OK. Now press \"Keep this firmware\"", kBlack);
      y += 28;
      c.text(kFontBold, lx, y, "on the page (or run the helper's confirm).", kBlack);
    }
    y += 24;
    if (s.minutesLeft >= 0)
      snprintf(line, sizeof(line), "Otherwise it rolls back to the previous firmware in %d min.", s.minutesLeft);
    else
      snprintf(line, sizeof(line), "Otherwise it rolls back to the previous firmware.");
    c.text(kFontBold, lx, y, line, kBlack);
  } else {
    c.text(kFontSmall, lx, y, "WiFi turns off when update mode ends (button B, restart from the page,", kBlack);
    y += 22;
    snprintf(line, sizeof(line), "or %d minutes without any request). The slate then restarts with the new files.",
             (int)(TS_UPDATE_IDLE_MS / 60000UL));
    c.text(kFontSmall, lx, y, line, kBlack);
  }

  const char *hint = s.mode == UpdateScreenInfo::Mode::Trial ? "B: reject new firmware (roll back)"
                                                             : "B: leave update mode (restarts)";
  c.text(kFontBold, lx, c.height() - 20, hint, kBlack);
  if (s.battPct >= 0) {
    snprintf(line, sizeof(line), "Battery %.2f V (%d%%)", s.battV, s.battPct);
    c.text(kFontSmall, c.width() - 24 - Canvas::textWidth(kFontSmall, line), c.height() - 20, line, kBlack);
  }
}

}  // namespace ts
