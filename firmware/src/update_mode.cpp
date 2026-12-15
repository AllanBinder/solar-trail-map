#include "update_mode.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_littlefs.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>

#include "buttons.h"
#include "device_id.h"
#include "epd_display.h"
#include "ota_guard.h"
#include "power.h"
#include "refresh_policy.h"
#include "storage.h"
#include "ts_config.h"
#include "update_logic.h"
#include "update_page.h"

namespace update_mode {

namespace {

using ts::UpdateScreenInfo;

// Uploads are written here and renamed to their final name only when they are
// complete, so a broken upload never leaves a half file under a pack's name.
// Removed whenever update mode starts. Not in /maps or /trails, so the app
// never sees it.
const char *const kTmpPath = "/.upload.part";
// NVS namespace for the saved networks. Since 1.3.2: "n" (count, its
// presence marks the list format), "s0".."s4" names, "p0".."p4" passwords,
// oldest first. 1.3.1 and older used "ssid" + "pass" (one network); those keys
// are read once as slot 1 while "n" is absent and kept (so a rollback to the
// old firmware still finds its network) until that network is forgotten.
const char *const kWifiNs = "tswifi";

// WebServer reads an upload body with the client's Stream timeout, but only
// sets that timeout after the request is parsed, so a body would otherwise be
// read with Stream's 1 s default. _currentClient is protected: expose it.
class SlateServer : public WebServer {
 public:
  using WebServer::WebServer;
  void setBodyTimeout(uint32_t seconds) { _currentClient.setTimeout(seconds); }
};

struct State {
  EpdDisplay *display = nullptr;
  uint8_t *frame = nullptr;
  Buttons *buttons = nullptr;
  // 1-bit only (no gray settle): this screen is text.
  ts::RefreshPolicy policy{false, TS_PARTIALS_BEFORE_FULL, 0};
  ts::UpdateRedrawGate gate{TS_UPDATE_PROGRESS_REDRAW_MS, TS_UPDATE_PROGRESS_STEP_PCT};
  bool firstDraw = true;
  UpdateScreenInfo info;
  SlateServer *server = nullptr;
  bool fsOk = false;
  bool fsSkipped = false;  // the last mount attempt crashed: not tried this time
  bool trial = false;
  bool armed = false;      // trial: UP + DOWN held on the slate (buttons proven)
  ts::HoldDetector hold{TS_RECOVERY_HOLD_MS};
  QuietExit quiet = QuietExit::None;  // where to go back to if nobody logs in
  bool personSeen = false; // a request with the right password was handled
  bool displayDead = false;
  uint32_t startMs = 0;
  uint32_t trialStart = 0;
  uint32_t lastRequest = 0;
  char ssid[33] = {0};
  char password[20] = {0};
  bool staUp = false;
  bool mdnsUp = false;
  ts::SavedNets nets;          // saved networks (RAM copy of NVS)
  char joinedSsid[33] = {0};   // the one joined this time, empty if none
  uint32_t exitAt = 0;        // 0 = stay
  bool firmwareReady = false;  // new firmware written; only a restart is left
  int lastMinutes = -1;
} S;

// ---------------------------------------------------------- upload state
struct Upload {
  enum class Kind : uint8_t { None, File, Firmware };
  Kind kind = Kind::None;
  bool active = false;  // accepted and receiving
  bool done = false;    // finished and stored
  int parts = 0;        // multipart file fields seen (only the first is used)
  int code = 0;         // HTTP status when it failed or was refused
  char msg[320] = {0};
  bool exact = false;   // expected is the exact size (raw body)
  uint32_t expected = 0, written = 0;
  // file
  char path[64] = {0};
  char name[40] = {0};
  bool isMap = false;
  // The first bytes are held back and checked before anything is written or
  // an old file is deleted (map: TPK1 header; trail being replaced: "<gpx").
  uint8_t head[256] = {0};
  size_t headLen = 0;
  bool headDone = false;
  bool deleteOld = false;   // replace: delete the old file once the head checks out
  bool oldDeleted = false;  // the old file of this name is gone
  File f;
  // firmware
  ts::FirmwareSniffer sniff;
  char md5[33] = {0};
};
Upload U;

void resetUpload() {
  if (U.f) U.f.close();
  U = Upload();
}

// ----------------------------------------------------------------- screen
int trialMinutesLeft(uint32_t now) {
  const uint32_t el = now - S.trialStart;
  return el >= TS_UPDATE_TRIAL_MS ? 0 : (int)((TS_UPDATE_TRIAL_MS - el + 59999UL) / 60000UL);
}

void draw() {
  if (!S.display || !S.frame || S.displayDead) return;
  const uint32_t now = millis();
  snprintf(S.info.status, sizeof(S.info.status), "%s", S.gate.line());
  S.info.minutesLeft = S.trial ? trialMinutesLeft(now) : -1;
  float v = power::batteryVolts();
  S.info.battV = v;
  S.info.battPct = power::batteryPercent(v);
  ts::Canvas c(TS_SCREEN_W, TS_SCREEN_H, S.frame);
  ts::renderUpdateScreen(c, S.info);
  ts::RefreshKind k = S.policy.onChange(S.firstDraw ? ts::ChangeKind::Screen : ts::ChangeKind::Overlay, now);
  S.firstDraw = false;
  feedLoopWDT();
  const uint32_t t0 = millis();
  S.display->show(S.frame, k);  // busy waits feed the watchdog (busyCallback below)
  feedLoopWDT();
  if (millis() - t0 > TS_UPDATE_DISPLAY_DEAD_MS) {
    // GxEPD2 gives up on a silent BUSY line only after its timeout per phase.
    // Stop drawing so update mode keeps serving WiFi at full speed.
    S.displayDead = true;
    Serial.printf("update: e-paper did not answer (%u ms); no more redraws in update mode\n",
                  (unsigned)(millis() - t0));
  }
  S.gate.drawn(millis());
}

// While the panel is busy: keep sampling the buttons (trial hold, B) and feed
// the loop watchdog, so a panel that never answers costs time, not a reset.
void busyCallback(const void *) {
  S.buttons->sample(millis());
  feedLoopWDT();
}

void maybeDraw() {
  if (S.gate.due(millis())) draw();
}

void status(const char *text, int pct = -1) {
  if (pct >= 0) Serial.printf("update: %s %d%%\n", text, pct);
  else Serial.printf("update: %s\n", text);
  S.gate.set(text, pct, millis());
}

// ------------------------------------------------------------------ util
void touch() { S.lastRequest = millis(); }

uint32_t fsFree() {
  if (!S.fsOk) return 0;
  size_t t = LittleFS.totalBytes(), u = LittleFS.usedBytes();
  return t > u ? (uint32_t)(t - u) : 0;
}

void jsonStr(String &o, const char *s) {
  o += '"';
  for (; *s; s++) {
    unsigned char ch = (unsigned char)*s;
    if (ch == '"' || ch == '\\') {
      o += '\\';
      o += (char)ch;
    } else if (ch < 0x20) {
      char b[8];
      snprintf(b, sizeof(b), "\\u%04x", ch);
      o += b;
    } else {
      o += (char)ch;
    }
  }
  o += '"';
}

int countFiles(const char *dir) {
  File d = LittleFS.open(dir);
  if (!d || !d.isDirectory()) return 0;
  int n = 0;
  for (File f = d.openNextFile(); f; f = d.openNextFile())
    if (!f.isDirectory()) n++;
  return n;
}

// Calls fn(path, size) for every file in /maps and /trails.
template <typename F>
void forEachFile(F fn) {
  if (!S.fsOk) return;
  for (const char *dir : {TS_MAPS_DIR, TS_TRAILS_DIR}) {
    File d = LittleFS.open(dir);
    if (!d || !d.isDirectory()) continue;
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
      if (f.isDirectory()) continue;
      const char *name = f.name();
      const char *slash = strrchr(name, '/');
      if (slash) name = slash + 1;
      char path[96];
      snprintf(path, sizeof(path), "%s/%s", dir, name);
      fn(path, (uint32_t)f.size());
    }
  }
}

void mountFs() {
  lfs_guard::Mount m = lfs_guard::mount();
  S.fsOk = m == lfs_guard::Mount::Ok;
  S.fsSkipped = m == lfs_guard::Mount::SkippedAfterCrash;
  if (!S.fsOk) {
    snprintf(S.info.fsNote, sizeof(S.info.fsNote), "%s",
             S.fsSkipped ? "Storage skipped (last mount crashed): upload firmware or Format"
                         : "Storage not mounted: upload firmware or Format");
    Serial.printf("update: %s\n", S.info.fsNote);
    return;
  }
  S.info.fsNote[0] = 0;
  if (LittleFS.exists(kTmpPath)) LittleFS.remove(kTmpPath);
  if (!LittleFS.exists(TS_MAPS_DIR)) LittleFS.mkdir(TS_MAPS_DIR);
  if (!LittleFS.exists(TS_TRAILS_DIR)) LittleFS.mkdir(TS_TRAILS_DIR);
}

// --------------------------------------------------------- HTTP plumbing
bool authorized() { return S.server->authenticate(TS_UPDATE_USER, S.password); }

// A state-changing request from a browser must come from this page (cheap
// protection against another web site posting with the cached login). curl
// sends no Origin header and passes.
bool originOk() {
  String o = S.server->header("Origin");
  if (!o.length()) return true;
  return o == String("http://") + S.server->hostHeader();
}

void askLogin() {
  S.server->requestAuthentication(BASIC_AUTH, "Trail Slate",
                                  "Login needed: user " TS_UPDATE_USER ", password from the slate's screen\n");
}

void reply(int code, const char *text) {
  String t = text;
  if (!t.endsWith("\n")) t += '\n';
  S.server->send(code, "text/plain", t);
}

// For plain (non-upload) requests: login + origin.
bool guard(bool changesState) {
  touch();
  if (!authorized()) {
    askLogin();
    return false;
  }
  S.personSeen = true;
  if (changesState && !originOk()) {
    reply(403, "ERROR: request from another web page refused");
    return false;
  }
  return true;
}

bool isMultipart() { return S.server->header("Content-Type").startsWith("multipart/"); }

// Upload parameters. This WebServer version does not parse the query string
// of a raw-body request (and arg() would still hold the previous request's
// values), so raw uploads pass them as headers: X-Name, X-MD5, X-Replace.
// Multipart uploads (curl -F) may use either the headers or ?name= &md5=
// &replace= (their query string is parsed before the body).
String param(const char *header, const char *arg) {
  String v = S.server->header(header);
  if (v.length()) return v;
  if (isMultipart() && S.server->hasArg(arg)) return S.server->arg(arg);
  return String();
}

// --------------------------------------------------------------- uploads
void refuse(int code, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void refuse(int code, const char *fmt, ...) {
  U.active = false;
  U.code = code;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(U.msg, sizeof(U.msg), fmt, ap);
  va_end(ap);
}

void failUpload(int code, const char *why) {
  if (U.kind == Upload::Kind::File) {
    if (U.f) U.f.close();
    if (S.fsOk && LittleFS.exists(kTmpPath)) LittleFS.remove(kTmpPath);
  } else if (U.kind == Upload::Kind::Firmware) {
    Update.abort();  // otadata untouched: the current firmware stays the boot firmware
  }
  if (U.oldDeleted) {
    refuse(code, "ERROR: %s. The old %s had already been deleted to make room, so NO file of that name is installed "
                 "now: upload it again.",
           why, U.path);
    char st[48];
    snprintf(st, sizeof(st), "failed: no %.28s now", U.name);
    status(st);
  } else {
    refuse(code, "ERROR: %s", why);
    status("upload failed");
  }
  Serial.printf("update: upload failed: %s\n", why);
}

// Common checks at the start of any upload. False = refused (U says why).
bool uploadPreamble(Upload::Kind kind) {
  touch();
  U.parts++;
  if (U.parts > 1) return false;  // second file field in one form: ignored
  U.kind = kind;
  if (!authorized()) {
    refuse(401, "login needed");
    return false;
  }
  S.personSeen = true;
  // Read the body with a few seconds of patience per gap, not Stream's 1 s.
  S.server->setBodyTimeout(TS_UPDATE_BODY_TIMEOUT_S);
  if (!originOk()) {
    refuse(403, "ERROR: request from another web page refused");
    return false;
  }
  if (S.firmwareReady) {
    refuse(409, "ERROR: new firmware is written and the slate is restarting");
    return false;
  }
  return true;
}

void startFile(const String &nameIn, uint32_t size, bool exact) {
  if (!uploadPreamble(Upload::Kind::File)) return;
  // Name: X-Name (or ?name= for multipart) wins, else the multipart file name.
  String n = param("X-Name", "name");
  if (!n.length()) n = nameIn;
  if (!n.length())
    return refuse(400, "ERROR: no file name: send an X-Name header with a raw body, or use curl -F file=@name");
  int cut = max(n.lastIndexOf('/'), n.lastIndexOf('\\'));
  if (cut >= 0) n = n.substring(cut + 1);
  snprintf(U.name, sizeof(U.name), "%s", n.c_str());
  ts::UploadKind k = ts::classifyUploadName(n.c_str(), U.path, sizeof(U.path));
  if (!S.fsOk)
    return refuse(503, S.fsSkipped ? "ERROR: storage skipped because the last mount crashed; Format it (page or "
                                     "/api/format), or restart update mode to try mounting again"
                                   : "ERROR: storage is not mounted; format it first");
  if (k == ts::UploadKind::Invalid || n.length() >= sizeof(U.name))
    return refuse(400, "ERROR: bad file name '%s': use letters, digits, - _ . ending in .tpk (map) or .gpx (trail), "
                       "under 32 characters",
                  n.c_str());
  if (size == 0) return refuse(411, "ERROR: empty upload or no Content-Length");
  U.isMap = k == ts::UploadKind::Map;
  const bool exists = LittleFS.exists(U.path);
  if (!exists) {
    const int have = countFiles(U.isMap ? TS_MAPS_DIR : TS_TRAILS_DIR);
    const int limit = U.isMap ? TS_MAX_PACKS : TS_MAX_TRAIL_FILES;
    if (have >= limit)
      return refuse(409, "ERROR: already %d files in %s (the slate uses at most %d); delete one first", have,
                    U.isMap ? TS_MAPS_DIR : TS_TRAILS_DIR, limit);
  }
  uint32_t oldSize = 0;
  if (exists) {
    File o = LittleFS.open(U.path, "r");
    if (o) oldSize = (uint32_t)o.size();
  }
  // A pack and its replacement may not fit side by side. Refuse before
  // anything is touched; with replace=1, delete the old file only if the new
  // one then fits.
  const uint32_t need = ts::uploadNeedBytes(size, TS_UPDATE_FS_RESERVE);
  uint32_t free = fsFree();
  const String rp = param("X-Replace", "replace");
  const bool replace = rp.length() && rp != "0";
  if (need > free) {
    if (replace && exists && need <= free + oldSize) {
      // Deleted only after the first bytes of the new file check out (see
      // commitHead), which keeps the old one if the wrong file was sent.
      U.deleteOld = true;
    } else if (exists) {
      return refuse(507,
                    "ERROR: not enough space: %s needs %u KB, %u KB free. The old %s (%u KB) is still there: "
                    "delete it first, or upload with replace=1",
                    U.name, (unsigned)(need / 1024), (unsigned)(free / 1024), U.path, (unsigned)(oldSize / 1024));
    } else {
      return refuse(507, "ERROR: not enough space: %s needs %u KB, %u KB free. Delete something first", U.name,
                    (unsigned)(need / 1024), (unsigned)(free / 1024));
    }
  }
  if (LittleFS.exists(kTmpPath)) LittleFS.remove(kTmpPath);
  U.f = LittleFS.open(kTmpPath, "w");
  if (!U.f) return refuse(500, "ERROR: cannot create a file on the storage");
  U.active = true;
  U.exact = exact;
  U.expected = size;
  char st[48];
  snprintf(st, sizeof(st), "receiving %.30s", U.name);
  status(st, 0);
  maybeDraw();
}

void startFirmware(uint32_t size, bool exact) {
  if (!uploadPreamble(Upload::Kind::Firmware)) return;
  if (S.trial)
    return refuse(409, "ERROR: this firmware is on trial. Keep it first (or let it roll back), then upload another");
  const String md5 = param("X-MD5", "md5");
  if (md5.length() && !ts::parseMd5Hex(md5.c_str(), U.md5)) return refuse(400, "ERROR: md5 must be 32 hex digits");
  if (size == 0) return refuse(411, "ERROR: empty upload or no Content-Length");
  const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
  if (!next) return refuse(500, "ERROR: no OTA slot (was the OTA partition table flashed over USB?)");
  if (exact && size > next->size)
    return refuse(413, "ERROR: firmware is %u bytes, the slot holds %u", (unsigned)size, (unsigned)next->size);
  if (!Update.begin(exact ? size : UPDATE_SIZE_UNKNOWN, U_FLASH))
    return refuse(500, "ERROR: cannot start the update: %s", Update.errorString());
  if (U.md5[0]) Update.setMD5(U.md5);
  U.sniff.reset();
  U.active = true;
  U.exact = exact;
  U.expected = size;
  status("receiving firmware", 0);
  maybeDraw();
}

// Checks the held-back first bytes, deletes the old file for replace if
// needed, then writes them. False = failed (U says why).
bool commitHead() {
  U.headDone = true;
  if (U.isMap) {
    if (U.headLen < ts::kTpkCheckBytes) {
      failUpload(400, "too short for a map pack");
      return false;
    }
    if (const char *why = ts::tpkHeaderProblem(U.head, U.expected)) {
      failUpload(400, why);
      return false;
    }
  } else if (U.deleteOld && !ts::looksLikeGpx(U.head, U.headLen)) {
    failUpload(400, "does not look like a GPX file (no <gpx near the start); the old file was kept");
    return false;
  }
  if (U.deleteOld) {
    U.oldDeleted = true;
    LittleFS.remove(U.path);
    Serial.printf("update: replace: deleted %s to make room\n", U.path);
  }
  if (U.headLen && U.f.write(U.head, U.headLen) != U.headLen) {
    failUpload(507, "storage full while writing; the upload was removed");
    return false;
  }
  return true;
}

void chunk(const uint8_t *p, size_t n) {
  feedLoopWDT();  // a long upload, accepted or being drained, runs inside one handleClient() call
  if (!U.active || !n) return;
  touch();
  if (U.exact && U.written + n > U.expected) return failUpload(400, "more data than Content-Length");
  if (U.kind == Upload::Kind::File) {
    size_t off = 0;
    if (!U.headDone) {
      while (U.headLen < sizeof(U.head) && off < n) U.head[U.headLen++] = p[off++];
      const size_t want = U.isMap ? ts::kTpkCheckBytes : (U.deleteOld ? sizeof(U.head) : 0);
      if (U.headLen >= want && !commitHead()) return;
    }
    if (U.headDone && off < n && U.f.write(p + off, n - off) != n - off)
      return failUpload(507, "storage full while writing; the upload was removed");
  } else {
    U.sniff.feed(p, n);
    if (U.sniff.headerBad()) return failUpload(400, U.sniff.problem());
    if (Update.write(const_cast<uint8_t *>(p), n) != n) {
      char why[96];
      snprintf(why, sizeof(why), "flash write failed: %s", Update.errorString());
      return failUpload(500, why);
    }
  }
  U.written += n;
  if (U.expected) {
    int pct = (int)((uint64_t)U.written * 100 / U.expected);
    if (pct > 99) pct = 99;  // multipart sizes include the form overhead
    char st[48];
    if (U.kind == Upload::Kind::File) snprintf(st, sizeof(st), "receiving %.30s", U.name);
    else snprintf(st, sizeof(st), "receiving firmware");
    S.gate.set(st, pct, millis());
    maybeDraw();
  }
}

void finishUpload() {
  if (!U.active) return;
  touch();
  if (U.exact && U.written != U.expected) return failUpload(400, "upload incomplete");
  if (U.kind == Upload::Kind::File) {
    if (!U.headDone && !commitHead()) return;  // body shorter than the held-back head
    U.f.close();
    // A failed close (last block not written) shows as a short file: check
    // the size on flash before it replaces anything.
    {
      File chk = LittleFS.open(kTmpPath, "r");
      const uint32_t onFlash = chk ? (uint32_t)chk.size() : 0;
      if (chk) chk.close();
      if (onFlash != U.written) {
        char why[96];
        snprintf(why, sizeof(why), "written file has %u bytes, expected %u (storage error)", (unsigned)onFlash,
                 (unsigned)U.written);
        return failUpload(500, why);
      }
    }
    if (!LittleFS.rename(kTmpPath, U.path)) {
      // Some LittleFS builds refuse to rename over an existing file.
      if (LittleFS.exists(U.path)) U.oldDeleted = true;
      LittleFS.remove(U.path);
      if (!LittleFS.rename(kTmpPath, U.path)) return failUpload(500, "could not rename the upload to its name");
    }
    U.active = false;
    U.done = true;
    snprintf(U.msg, sizeof(U.msg), "OK: saved %s (%u bytes). The slate loads it when update mode ends.", U.path,
             (unsigned)U.written);
    char st[48];
    snprintf(st, sizeof(st), "saved %.30s", U.name);
    status(st);
  } else {
    const char *why = U.sniff.problem();
    if (why) return failUpload(400, why);
    // end(true): MD5 check (if given), then esp_ota_set_boot_partition(),
    // which verifies the image (checksum + SHA-256) before switching otadata.
    if (!Update.end(true)) {
      char m[96];
      snprintf(m, sizeof(m), "firmware rejected: %s", Update.errorString());
      return failUpload(400, m);
    }
    const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
    U.active = false;
    U.done = true;
    S.firmwareReady = true;
    snprintf(U.msg, sizeof(U.msg),
             "OK: firmware written to %s (%u bytes%s%s). Restarting into it on trial: keep it from the page "
             "or with the helper's confirm within %u minutes, or it rolls back.",
             next ? next->label : "?", (unsigned)U.written, U.md5[0] ? ", MD5 " : "", U.md5,
             (unsigned)(TS_UPDATE_TRIAL_MS / 60000UL));
    status("done, restarting");
    S.exitAt = millis() + 1500;  // let the reply go out first
  }
}

void uploadData(bool firmware) {
  if (isMultipart()) {
    HTTPUpload &up = S.server->upload();
    switch (up.status) {
      case UPLOAD_FILE_START:
        if (firmware) startFirmware((uint32_t)S.server->clientContentLength(), false);
        else startFile(up.filename, (uint32_t)S.server->clientContentLength(), false);
        break;
      case UPLOAD_FILE_WRITE:
        if (U.parts == 1) chunk(up.buf, up.currentSize);
        break;
      case UPLOAD_FILE_END:
        if (U.parts == 1) finishUpload();
        break;
      case UPLOAD_FILE_ABORTED:
        if (U.active) failUpload(400, "upload aborted");
        break;
    }
  } else {
    HTTPRaw &raw = S.server->raw();
    switch (raw.status) {
      case RAW_START:
        if (firmware) startFirmware((uint32_t)S.server->clientContentLength(), true);
        else startFile(String(), (uint32_t)S.server->clientContentLength(), true);
        break;
      case RAW_WRITE:
        chunk(raw.buf, raw.currentSize);
        break;
      case RAW_END:
        finishUpload();
        break;
      case RAW_ABORTED:
        if (U.active) failUpload(400, "upload aborted (connection stalled)");
        break;
    }
  }
}

void uploadReply() {
  touch();
  if (U.code == 401 || !authorized()) {
    askLogin();
  } else if (U.kind == Upload::Kind::None) {
    reply(400, "ERROR: no file in the request (send it as the body, e.g. curl --data-binary @file)");
  } else if (U.done) {
    reply(200, U.msg);
  } else {
    reply(U.code ? U.code : 500, U.msg[0] ? U.msg : "ERROR: upload failed");
  }
  resetUpload();
  maybeDraw();
}

// -------------------------------------------------------------- handlers
void handleRoot() {
  if (!guard(false)) return;
  S.server->send_P(200, "text/html", kUpdatePage);
}

void handleInfo() {
  if (!guard(false)) return;
  const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
  const esp_partition_t *run = esp_ota_get_running_partition();
  String o;
  o.reserve(1024);
  o += "{\"version\":";
  jsonStr(o, S.info.version);
  o += ",\"build\":";
  jsonStr(o, S.info.build);
  o += ",\"slot\":";
  jsonStr(o, ota_guard::runningLabel());
  o += ",\"nextSlot\":";
  jsonStr(o, next ? next->label : "");
  o += ",\"slotSize\":" + String(run ? run->size : 0);
  o += ",\"trial\":" + String(S.trial ? "true" : "false");
  o += ",\"armed\":" + String(S.armed ? "true" : "false");
  o += ",\"fromOff\":" + String(S.quiet == QuietExit::BackToOff ? "true" : "false");
  o += ",\"fromSleep\":" + String(S.quiet == QuietExit::BackToSleep ? "true" : "false");
  o += ",\"display\":" + String(S.displayDead ? "\"not answering\"" : (S.display ? "\"ok\"" : "\"none\""));
  o += ",\"trialMinutesLeft\":" + String(S.trial ? trialMinutesLeft(millis()) : -1);
  o += ",\"fs\":{\"mounted\":" + String(S.fsOk ? "true" : "false");
  o += ",\"skippedAfterCrash\":" + String(S.fsSkipped ? "true" : "false");
  o += ",\"total\":" + String(S.fsOk ? (uint32_t)LittleFS.totalBytes() : 0);
  o += ",\"used\":" + String(S.fsOk ? (uint32_t)LittleFS.usedBytes() : 0);
  o += ",\"free\":" + String(fsFree()) + "}";
  o += ",\"files\":[";
  bool first = true;
  forEachFile([&](const char *path, uint32_t size) {
    if (!first) o += ',';
    first = false;
    o += "{\"path\":";
    jsonStr(o, path);
    o += ",\"size\":" + String(size) + "}";
  });
  o += "],\"wifi\":{\"hotspot\":";
  jsonStr(o, S.ssid);
  o += ",\"joined\":";
  jsonStr(o, S.staUp ? S.joinedSsid : "");
  o += ",\"ip\":";
  jsonStr(o, S.staUp ? WiFi.localIP().toString().c_str() : "");
  o += ",\"saved\":[";  // names only, oldest first; passwords never leave the slate
  for (int i = 0; i < S.nets.count; i++) {
    if (i) o += ',';
    jsonStr(o, S.nets.net[i].ssid);
  }
  o += "],\"savedMax\":" + String(ts::kMaxSavedNets);
  o += "},\"battery\":{\"volts\":" + String(S.info.battV, 2) + ",\"pct\":" + String(S.info.battPct) + "}";
  o += ",\"limits\":{\"maxPacks\":" + String(TS_MAX_PACKS) + ",\"maxTrails\":" + String(TS_MAX_TRAIL_FILES) +
       ",\"nameMax\":31,\"reserve\":" + String((uint32_t)TS_UPDATE_FS_RESERVE) + "}}";
  S.server->send(200, "application/json", o);
}

void handleFiles() {
  if (!guard(false)) return;
  String o;
  forEachFile([&](const char *path, uint32_t size) { o += String(size) + "\t" + path + "\n"; });
  o += String("# free ") + fsFree() + " bytes\n";
  S.server->send(200, "text/plain", o);
}

void handleDelete() {
  if (!guard(true)) return;
  if (S.firmwareReady) return reply(409, "ERROR: restarting into the new firmware");
  String p = S.server->arg("path");
  if (!S.fsOk) return reply(503, "ERROR: storage is not mounted (Format it, or restart update mode)");
  if (!ts::isDeletablePath(p.c_str())) return reply(400, "ERROR: only files in /maps and /trails can be deleted");
  if (!LittleFS.exists(p)) return reply(404, (String("ERROR: no such file: ") + p).c_str());
  if (!LittleFS.remove(p)) return reply(500, "ERROR: delete failed");
  char st[48];
  snprintf(st, sizeof(st), "deleted %s", p.c_str() + p.lastIndexOf('/') + 1);
  status(st);
  reply(200, (String("OK: deleted ") + p + ", " + String(fsFree() / 1024) + " KB free").c_str());
}

void handleConfirm() {
  if (!guard(true)) return;
  if (!S.trial) return reply(200, "OK: not on trial, nothing to confirm");
  // The password over WiFi proves the network side; the buttons are the only
  // other way back into update mode on a sealed slate, so they must be proven
  // too before this firmware can be kept.
  if (!S.armed)
    return reply(409, "ERROR: not armed yet: hold UP + DOWN together on the slate for 2 s (the screen says so), "
                      "then confirm again");
  if (!ota_guard::markValid()) return reply(500, "ERROR: could not mark the firmware valid");
  S.trial = false;
  S.info.mode = UpdateScreenInfo::Mode::Menu;
  Serial.println("update: trial firmware kept (marked valid)");
  status("firmware kept");
  S.gate.touch();
  reply(200, "OK: firmware " TS_FW_VERSION " kept. Leave update mode with B or Restart when done.");
}

// Writes S.nets to NVS (count last, so a cut-off write keeps the old count).
bool saveNets(Preferences &p) {
  char k[4];
  bool ok = true;
  for (int i = 0; i < ts::kMaxSavedNets; i++) {
    snprintf(k, sizeof(k), "s%d", i);
    if (i < S.nets.count) {
      ok = ok && p.putString(k, S.nets.net[i].ssid) == strlen(S.nets.net[i].ssid);
      k[0] = 'p';
      // putString returns 0 for an empty value too: check by reading back.
      p.putString(k, S.nets.net[i].pass);
      ok = ok && p.getString(k, "x") == S.nets.net[i].pass;
    } else {
      if (p.isKey(k)) p.remove(k);
      k[0] = 'p';
      if (p.isKey(k)) p.remove(k);
    }
  }
  ok = ok && p.putUChar("n", (uint8_t)S.nets.count) == 1;
  return ok;
}

void handleWifi() {
  if (!guard(true)) return;
  Preferences p;
  if (!p.begin(kWifiNs, false)) return reply(500, "ERROR: cannot open NVS");
  if (S.server->hasArg("clear") && S.server->arg("clear") != "0") {
    p.clear();  // also the 1.3.1 keys
    p.end();
    S.nets.clear();
    return reply(200, "OK: all saved networks forgotten. Only the hotspot is used from now on.");
  }
  if (S.server->hasArg("forget")) {
    const String f = S.server->arg("forget");
    if (!S.nets.forget(f.c_str())) {
      p.end();
      return reply(404, (String("ERROR: no saved network named \"") + f + "\"").c_str());
    }
    const bool ok = saveNets(p);
    // The 1.3.1 copy of this network goes too (it is kept only for a rollback).
    if (p.isKey("ssid") && p.getString("ssid", "") == f) {
      p.remove("ssid");
      if (p.isKey("pass")) p.remove("pass");
    }
    p.end();
    if (!ok) return reply(500, "ERROR: could not write the network list to NVS");
    return reply(200, (String("OK: forgot \"") + f + "\" (from the next start). " + String(S.nets.count) +
                       " saved network(s) left.")
                          .c_str());
  }
  String ssid = S.server->arg("ssid"), pass = S.server->arg("pass");
  if (const char *why = ts::wifiCredsProblem(ssid.c_str(), pass.c_str())) {
    p.end();
    return reply(400, (String("ERROR: ") + why).c_str());
  }
  char evicted[33];
  const ts::SavedNets::Added r = S.nets.add(ssid.c_str(), pass.c_str(), evicted, sizeof(evicted));
  const bool ok = saveNets(p);
  p.end();
  if (!ok) return reply(500, "ERROR: could not write the network list to NVS");
  String m = String("OK: ");
  if (r == ts::SavedNets::Added::Replaced) m += String("updated the password of \"") + ssid + "\".";
  else m += String("saved network \"") + ssid + "\".";
  if (r == ts::SavedNets::Added::EvictedOldest)
    m += String(" The list holds ") + String(ts::kMaxSavedNets) + ", so the oldest, \"" + evicted +
         "\", was forgotten.";
  m += " Used from the next time update mode starts.";
  reply(200, m.c_str());
}

void handleRestart() {
  if (!guard(true)) return;
  reply(200, S.trial ? "OK: restarting. This firmware was not kept, so the slate goes back to the previous one."
                     : "OK: leaving update mode and restarting.");
  status(S.trial ? "rolling back" : "restarting");
  S.exitAt = millis() + 500;
}

void handleFormat() {
  if (!guard(true)) return;
  if (S.server->arg("really") != "yes") return reply(400, "ERROR: add really=yes to erase all maps and trails");
  if (S.firmwareReady) return reply(409, "ERROR: restarting into the new firmware");
  status("formatting storage");
  draw();
  // Erasing the whole partition can take longer than the loop watchdog
  // period. Stretch the watchdog (not disable it) for this one operation.
  // esp_littlefs_format() by label works without a mount (also when the
  // mount was skipped after a crash).
  esp_task_wdt_init(120, true);
  LittleFS.end();
  bool ok = esp_littlefs_format(lfs_guard::label()) == ESP_OK;
  esp_task_wdt_init(TS_WATCHDOG_S, true);
  feedLoopWDT();
  mountFs();
  status(ok && S.fsOk ? "storage formatted" : "format failed");
  reply(ok && S.fsOk ? 200 : 500, ok && S.fsOk ? "OK: storage formatted (empty)" : "ERROR: format failed");
}

void handleNotFound() {
  touch();
  reply(404, "ERROR: not found. See README.md (Update over WiFi) for the endpoints.");
}

// ------------------------------------------------------------------ WiFi
void loadNets() {
  S.nets.clear();
  Preferences p;
  if (!p.begin(kWifiNs, true)) return;  // namespace absent: nothing saved
  const bool haveList = p.isKey("n");
  if (haveList) {
    int n = p.getUChar("n", 0);
    if (n > ts::kMaxSavedNets) n = ts::kMaxSavedNets;
    char k[4];
    for (int i = 0; i < n; i++) {
      snprintf(k, sizeof(k), "s%d", i);
      const String ss = p.getString(k, "");
      k[0] = 'p';
      const String pw = p.getString(k, "");
      if (!ts::wifiCredsProblem(ss.c_str(), pw.c_str())) S.nets.add(ss.c_str(), pw.c_str());
    }
  } else {
    const String ss = p.getString("ssid", ""), pw = p.getString("pass", "");
    ts::migrateLegacyNet(S.nets, false, ss.c_str(), pw.c_str());
    if (S.nets.count) Serial.printf("update: saved network from 1.3.1 (%s) taken over as slot 1\n", ss.c_str());
  }
  p.end();
}

// Waits up to ms for the STA to connect, keeping the watchdog fed and the
// buttons sampled.
bool waitJoined(uint32_t ms) {
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < ms) {
    feedLoopWDT();
    S.buttons->sample(millis());
    delay(50);
  }
  return WiFi.status() == WL_CONNECTED;
}

// Scans, then joins the saved network with the strongest signal (falling back
// to the next ones, or to all of them in saved order if the scan saw none),
// all within TS_UPDATE_JOIN_MS.
void joinSavedNetwork() {
  WiFi.setHostname(TS_UPDATE_MDNS_NAME);
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(TS_UPDATE_TX_POWER);
  const uint32_t t0 = millis();
  status("looking for saved networks");
  constexpr int kMaxHits = 16;
  ts::ScanHit hits[kMaxHits];
  uint8_t bssid[kMaxHits][6];
  int32_t chan[kMaxHits];
  bool hasBssid[kMaxHits];
  int nHits = 0;
  int16_t r = WiFi.scanNetworks(true, false, false, TS_UPDATE_SCAN_CHAN_MS);
  while (r == WIFI_SCAN_RUNNING && millis() - t0 < TS_UPDATE_SCAN_MS) {
    feedLoopWDT();
    S.buttons->sample(millis());
    delay(50);
    r = WiFi.scanComplete();
  }
  if (r == WIFI_SCAN_RUNNING) esp_wifi_scan_stop();
  // Keep only hits for saved names (a busy place can have dozens of networks).
  for (int i = 0; i < r && nHits < kMaxHits; i++) {
    const String name = WiFi.SSID(i);
    if (S.nets.find(name.c_str()) < 0) continue;
    snprintf(hits[nHits].ssid, sizeof(hits[nHits].ssid), "%s", name.c_str());
    hits[nHits].rssi = WiFi.RSSI(i);
    const uint8_t *b = WiFi.BSSID(i);
    hasBssid[nHits] = b != nullptr;
    if (b) memcpy(bssid[nHits], b, 6);
    chan[nHits] = WiFi.channel(i);
    nHits++;
  }
  Serial.printf("update: scan %s, %d network(s), %d saved one(s) seen, %u ms\n",
                r >= 0 ? "done" : (r == WIFI_SCAN_RUNNING ? "cut short" : "failed"), r > 0 ? r : 0, nHits,
                (unsigned)(millis() - t0));
  WiFi.scanDelete();
  int order[ts::kMaxSavedNets], hitIdx[ts::kMaxSavedNets];
  const int n = ts::planJoinOrder(S.nets, hits, nHits, order, hitIdx);
  int tried = 0;
  for (int k = 0; k < n && !S.staUp; k++) {
    const uint32_t el = millis() - t0;
    if (el + 1000 > TS_UPDATE_JOIN_MS) break;  // under a second left: not worth it
    const uint32_t ms = ts::joinAttemptMs(TS_UPDATE_JOIN_MS - el, n - k, TS_UPDATE_JOIN_MIN_MS);
    const ts::SavedNet &net = S.nets.net[order[k]];
    char st[56];
    snprintf(st, sizeof(st), "joining %s", net.ssid);
    status(st);
    WiFi.disconnect();
    const int h = hitIdx[k];
    // Seen in the scan: go straight to that access point and channel.
    if (h >= 0 && hasBssid[h]) WiFi.begin(net.ssid, net.pass, chan[h], bssid[h]);
    else WiFi.begin(net.ssid, net.pass);
    tried++;
    if (waitJoined(ms)) {
      S.staUp = true;
      snprintf(S.joinedSsid, sizeof(S.joinedSsid), "%s", net.ssid);
    } else {
      Serial.printf("update: could not join %s (%u ms)\n", net.ssid, (unsigned)ms);
    }
  }
  if (!S.staUp) {
    WiFi.disconnect(true);
    if (n == 1 && tried == 1)
      snprintf(S.info.netNote, sizeof(S.info.netNote), "Could not join \"%.24s\": hotspot only", S.nets.net[0].ssid);
    else if (!nHits)
      snprintf(S.info.netNote, sizeof(S.info.netNote), "No saved network found: hotspot only");
    else
      snprintf(S.info.netNote, sizeof(S.info.netNote), "Could not join a saved network: hotspot only");
  }
}

void startWifi() {
  WiFi.persistent(false);  // never write WiFi settings to NVS behind our back
  loadNets();
  if (S.nets.count) joinSavedNetwork();
  // The own hotspot is always on (with a joined network it shares its channel).
  WiFi.mode(S.staUp ? WIFI_AP_STA : WIFI_AP);
  WiFi.setTxPower(TS_UPDATE_TX_POWER);
  bool ap = WiFi.softAP(S.ssid, S.password);
  if (!ap) {
    delay(200);
    ap = WiFi.softAP(S.ssid, S.password);
  }
  snprintf(S.info.apUrl, sizeof(S.info.apUrl), "http://%s", WiFi.softAPIP().toString().c_str());
  if (!ap) snprintf(S.info.netNote, sizeof(S.info.netNote), "Hotspot failed to start");
  Serial.printf("update: hotspot %s %s, password %s, %s\n", S.ssid, ap ? "up" : "FAILED", S.password, S.info.apUrl);
  if (S.staUp) {
    snprintf(S.info.netSsid, sizeof(S.info.netSsid), "%s", S.joinedSsid);
    snprintf(S.info.netUrl, sizeof(S.info.netUrl), "http://%s", WiFi.localIP().toString().c_str());
    S.mdnsUp = MDNS.begin(TS_UPDATE_MDNS_NAME);
    if (S.mdnsUp) MDNS.addService("http", "tcp", 80);
    snprintf(S.info.mdnsUrl, sizeof(S.info.mdnsUrl), "http://%s.local", TS_UPDATE_MDNS_NAME);
    Serial.printf("update: joined %s as %s (mDNS %s)\n", S.joinedSsid, S.info.netUrl, S.mdnsUp ? "on" : "failed");
  }
}

void startServer() {
  S.server = new SlateServer(80);
  static const char *hdrs[] = {"Origin", "Content-Type", "X-Name", "X-MD5", "X-Replace"};
  S.server->collectHeaders(hdrs, sizeof(hdrs) / sizeof(hdrs[0]));
  S.server->on("/", HTTP_GET, handleRoot);
  S.server->on("/api/info", HTTP_GET, handleInfo);
  S.server->on("/api/files", HTTP_GET, handleFiles);
  S.server->on("/api/upload", HTTP_POST, uploadReply, [] { uploadData(false); });
  S.server->on("/api/firmware", HTTP_POST, uploadReply, [] { uploadData(true); });
  S.server->on("/api/delete", HTTP_POST, handleDelete);
  S.server->on("/api/confirm", HTTP_POST, handleConfirm);
  S.server->on("/api/wifi", HTTP_POST, handleWifi);
  S.server->on("/api/restart", HTTP_POST, handleRestart);
  S.server->on("/api/format", HTTP_POST, handleFormat);
  S.server->onNotFound(handleNotFound);
  S.server->begin();
}

[[noreturn]] void leave() {
  const bool rollBack = S.trial;
  // Woken from "off" by the recovery buttons and nobody logged in (e.g. a
  // squeeze in a bag): go back to off rather than turning the slate on. Any
  // login means a person is using it on purpose, so it restarts normally.
  const bool quiet = S.quiet != QuietExit::None && !S.personSeen && !S.firmwareReady;
  const bool backToOff = quiet && S.quiet == QuietExit::BackToOff;
  const bool backToSleep = quiet && S.quiet == QuietExit::BackToSleep;
  if (backToOff) status("off: hold LEFT + B to turn on");
  else if (backToSleep) status("asleep: press any button");
  else if (!S.firmwareReady) status(rollBack ? "rolling back to the previous firmware" : "restarting");
  maybeDraw();  // only if that text is not on the screen yet
  if (S.display) S.display->sleep();
  if (S.server) {
    S.server->stop();
    delete S.server;
    S.server = nullptr;
  }
  if (S.mdnsUp) MDNS.end();
  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  if (S.fsOk) LittleFS.end();
  Serial.printf("update: leaving update mode (%s)\n", rollBack ? "rollback" : "restart");
  Serial.flush();
  delay(100);
  if (rollBack) ota_guard::rejectAndReboot();
  if (backToOff) {
    const int *k = Buttons::kPins;
    power::powerOff(k[(int)TS_POWER_BTN_1], k[(int)TS_POWER_BTN_2], k[(int)TS_RECOVERY_BTN_1],
                    k[(int)TS_RECOVERY_BTN_2]);
  }
  // Held buttons (the squeeze) are left out of the wake mask.
  if (backToSleep) power::deepSleep(false);
  esp_restart();
  for (;;) {
  }
}

}  // namespace

void run(EpdDisplay *display, uint8_t *frame, Buttons &buttons, Reason why, const char *buildStamp,
         QuietExit quiet) {
  S.display = display;
  S.frame = frame;
  S.buttons = &buttons;
  if (display) display->setBusyCallback(busyCallback);
  S.trial = why == Reason::Trial;
  S.quiet = quiet;
  S.trialStart = S.startMs = millis();
  device_id::ssid(S.ssid, sizeof(S.ssid));
  device_id::password(S.password, sizeof(S.password));
  UpdateScreenInfo &in = S.info;
  in.mode = why == Reason::Trial      ? UpdateScreenInfo::Mode::Trial
            : why == Reason::Recovery ? UpdateScreenInfo::Mode::Recovery
                                      : UpdateScreenInfo::Mode::Menu;
  snprintf(in.version, sizeof(in.version), "%s", TS_FW_VERSION);
  snprintf(in.build, sizeof(in.build), "%s", buildStamp ? buildStamp : "?");
  snprintf(in.ssid, sizeof(in.ssid), "%s", S.ssid);
  snprintf(in.password, sizeof(in.password), "%s", S.password);
  snprintf(in.user, sizeof(in.user), "%s", TS_UPDATE_USER);
  Serial.printf("update: update mode (%s), firmware %s built %s, running %s\n",
                why == Reason::Trial ? "trial" : why == Reason::Recovery ? "recovery" : "menu", TS_FW_VERSION,
                in.build, ota_guard::runningLabel());

  status("starting WiFi");
  draw();
  // WiFi and the server first: nothing about the filesystem may stand
  // between a broken slate and a firmware upload. The mount (crash-guarded)
  // comes after.
  startWifi();
  startServer();
  touch();
  mountFs();
  status(S.trial ? "let go, then hold UP + DOWN" : "waiting");
  draw();
  // The arming hold only counts from here, and only after both buttons have
  // been seen released (a hold from before, or a stuck pin, cannot arm it).
  S.hold.reset();
  ButtonEvent ev;
  while (buttons.next(ev)) {
  }  // presses from before the screen was up do not count

  for (;;) {
    feedLoopWDT();
    S.server->handleClient();
    // A whole request (with its body) is handled inside one handleClient()
    // call, so an upload still "active" here lost its connection midway. And
    // an aborted request never reaches uploadReply(), so always start the
    // next request from a clean upload state.
    if (U.active) failUpload(400, "connection lost during upload");
    resetUpload();
    const uint32_t now = millis();
    buttons.sample(now);
    while (buttons.next(ev))
      if (ev.button == ts::Button::B && !S.exitAt) S.exitAt = now ? now : 1;
    if (!S.exitAt && now - S.lastRequest > TS_UPDATE_IDLE_MS) {
      status(S.trial ? "no requests, rolling back" : "no requests for a while, restarting");
      S.exitAt = now ? now : 1;
    }
    if (!S.exitAt && S.quiet != QuietExit::None && !S.personSeen && now - S.startMs > TS_UPDATE_FROM_OFF_IDLE_MS) {
      status("nobody connected");
      S.exitAt = now ? now : 1;
    }
    // Trial: UP + DOWN held together (debounced, through Buttons like every
    // other press) arms the confirm.
    if (S.trial && !S.armed &&
        S.hold.feed(buttons.isDown(TS_RECOVERY_BTN_1), buttons.isDown(TS_RECOVERY_BTN_2), now)) {
      S.armed = true;
      S.info.armed = true;
      Serial.println("update: UP + DOWN held, confirm is armed");
      status("buttons OK, waiting for Keep");
    }
    if (!S.exitAt && S.trial && now - S.trialStart > TS_UPDATE_TRIAL_MS) {
      status("not kept in time, rolling back");
      S.exitAt = now ? now : 1;
    }
    if (S.exitAt && (int32_t)(now - S.exitAt) >= 0) leave();
    if (S.trial) {
      // Count down on screen once a minute (only between requests).
      int mins = trialMinutesLeft(now);
      if (mins != S.lastMinutes) {
        if (S.lastMinutes >= 0) S.gate.touch();
        S.lastMinutes = mins;
      }
    }
    maybeDraw();
    delay(2);
  }
}

}  // namespace update_mode
