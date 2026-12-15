// Trails loaded from GPX files, stored projected (world units) so drawing is
// integer shifts. Polylines are one flat point array plus segment starts.
#pragma once

#include <stdint.h>

#include <vector>

#include "gpx.h"
#include "mercator.h"
#include "tpk.h"

namespace ts {

struct Waypoint {
  WorldPt p;
  char name[24];  // ASCII-folded, truncated
  uint8_t rank;   // label importance from the GPX type/sym/desc (label_layout.h)
};

class TrailSet : public GpxSink {
 public:
  TrailSet(uint32_t maxPoints = 60000, uint32_t maxWaypoints = 200) : maxPoints_(maxPoints), maxWpts_(maxWaypoints) {}

  void clear();
  // Parse one GPX file. Returns false on read error (what was parsed is kept).
  bool loadGpx(RandomAccessFile &f);
  bool loadGpxText(const char *text, uint32_t len);

  const std::vector<WorldPt> &points() const { return pts_; }
  // Index in points() where each polyline starts; polyline i ends at start(i+1).
  const std::vector<uint32_t> &segmentStarts() const { return segs_; }
  const std::vector<Waypoint> &waypoints() const { return wpts_; }
  uint32_t files() const { return files_; }
  bool truncated() const { return truncated_; }
  bool empty() const { return pts_.empty() && wpts_.empty(); }

  // GpxSink
  void onSegmentStart(GpxPointKind kind) override;
  void onPoint(GpxPointKind kind, double lat, double lon) override;
  void onWaypoint(double lat, double lon, const char *name, const char *kind) override;

 private:
  uint32_t maxPoints_, maxWpts_;
  std::vector<WorldPt> pts_;
  std::vector<uint32_t> segs_;
  std::vector<Waypoint> wpts_;
  bool segOpen_ = false;
  uint32_t files_ = 0;
  bool truncated_ = false;
};

}  // namespace ts
