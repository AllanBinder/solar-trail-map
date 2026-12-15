#include "trails.h"

#include "label_layout.h"

#include <string.h>

namespace ts {

void TrailSet::clear() {
  pts_.clear();
  segs_.clear();
  wpts_.clear();
  segOpen_ = false;
  files_ = 0;
  truncated_ = false;
}

void TrailSet::onSegmentStart(GpxPointKind) {
  // Open lazily on the first point, so empty segments leave no trace.
  segOpen_ = false;
}

void TrailSet::onPoint(GpxPointKind, double lat, double lon) {
  if (pts_.size() >= maxPoints_) {
    truncated_ = true;
    return;
  }
  if (!segOpen_) {
    // Drop a previous single-point polyline (cannot be drawn as a line).
    if (!segs_.empty() && pts_.size() - segs_.back() == 1) {
      pts_.pop_back();
      segs_.pop_back();
    }
    segs_.push_back((uint32_t)pts_.size());
    segOpen_ = true;
  }
  pts_.push_back(latLonToWorld(lat, lon));
}

void TrailSet::onWaypoint(double lat, double lon, const char *name, const char *kind) {
  if (wpts_.size() >= maxWpts_) {
    truncated_ = true;
    return;
  }
  Waypoint w;
  w.p = latLonToWorld(lat, lon);
  foldToAscii(name ? name : "", w.name, sizeof(w.name));
  w.rank = waypointRank(kind);
  wpts_.push_back(w);
}

bool TrailSet::loadGpxText(const char *text, uint32_t len) {
  GpxParser p(*this);
  segOpen_ = false;
  p.feed(text, len);
  segOpen_ = false;
  files_++;
  return true;
}

bool TrailSet::loadGpx(RandomAccessFile &f) {
  GpxParser p(*this);
  segOpen_ = false;
  char buf[512];
  uint32_t size = f.size(), off = 0;
  bool ok = true;
  while (off < size) {
    uint32_t n = size - off;
    if (n > sizeof(buf)) n = sizeof(buf);
    if (!f.readAt(off, buf, n)) {
      ok = false;
      break;
    }
    p.feed(buf, n);
    off += n;
  }
  segOpen_ = false;
  files_++;
  return ok;
}

}  // namespace ts
