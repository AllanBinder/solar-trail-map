// Streaming GPX 1.1 parser. Feed it any number of chunks (down to one byte at
// a time); it never holds the document, only the current tag, one attribute
// and the waypoint name being read. Reports:
//   - track points (trk/trkseg/trkpt) and route points (rte/rtept),
//   - a segment break at every trkseg and rte start,
//   - waypoints (wpt) with their <name> and a "kind": the text of their
//     <type>, <sym> and <desc> children joined by spaces (truncated), used
//     only to rank labels (peak, lake, camp site, ...). At </wpt>.
// Everything inside <extensions> is ignored, as are comments, processing
// instructions, DOCTYPE, ele/time and unknown elements. Namespace prefixes
// (gpx:trkpt) are stripped. Tolerant of sloppy files: mismatched close tags
// just pop the stack.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ts {

enum class GpxPointKind : uint8_t { Track, Route };

class GpxSink {
 public:
  virtual ~GpxSink() {}
  virtual void onSegmentStart(GpxPointKind kind) = 0;
  virtual void onPoint(GpxPointKind kind, double lat, double lon) = 0;
  // kind: see above, "" when the waypoint has none of those children.
  virtual void onWaypoint(double lat, double lon, const char *name, const char *kind) = 0;
};

class GpxParser {
 public:
  explicit GpxParser(GpxSink &sink) : sink_(sink) { reset(); }
  void reset();
  void feed(const char *data, size_t n);
  void feed(char c);

  uint32_t points() const { return points_; }
  uint32_t waypoints() const { return waypoints_; }
  uint32_t badPoints() const { return bad_; }  // points with a missing/invalid lat or lon

  static constexpr int kNameMax = 96;  // raw UTF-8 bytes of a waypoint name
  static constexpr int kKindMax = 47;  // raw bytes of the joined type/sym/desc text

 private:
  enum State : uint8_t {
    Text, Lt, Name, Attrs, AttrName, AttrEq, AttrVal, SlashEnd, EndName, EndTail, Bang, Comment, Cdata, Decl, Pi
  };
  enum Elem : uint8_t { EOther, EGpx, ETrk, ETrkseg, ETrkpt, ERte, ERtept, EWpt, EName, EKind, EExt };

  void openElement();
  void attribute();
  void finishStartTag(bool selfClosing);
  void closeElement();
  void textChar(char c);
  void appendName(char c);
  Elem top() const { return depth_ > 0 && depth_ <= kMaxDepth ? stack_[depth_ - 1] : EOther; }
  Elem parent() const { return depth_ > 1 && depth_ - 1 <= kMaxDepth ? stack_[depth_ - 2] : EOther; }

  static constexpr int kMaxDepth = 24;
  static constexpr int kTokMax = 32;

  GpxSink &sink_;
  State st_;
  char tok_[kTokMax];  // tag or attribute name
  int tokLen_;
  char val_[kTokMax];  // attribute value
  int valLen_;
  char quote_;
  char bang_[8];
  int bangLen_;
  int declDepth_;
  char last1_, last2_;
  Elem stack_[kMaxDepth];
  int depth_;
  int extDepth_;  // depth of the <extensions> element we are inside, 0 = none
  // current point / waypoint
  double lat_, lon_;
  bool haveLat_, haveLon_;
  double wLat_, wLon_;
  bool wValid_;
  char name_[kNameMax + 1];
  int nameLen_;
  char kind_[kKindMax + 1];
  int kindLen_;
  uint8_t capture_;  // 0 none, 1 into name_, 2 into kind_
  char ent_[10];
  int entLen_;  // -1 when not inside an entity
  uint32_t points_, waypoints_, bad_;
};

// Fold a UTF-8 string to printable ASCII for the 7-bit map fonts: accented
// Latin and Vietnamese letters lose their marks (Đà Lạt -> Da Lat), other
// non-ASCII becomes '?'. dst gets at most cap - 1 chars plus a NUL.
void foldToAscii(const char *src, char *dst, size_t cap);

}  // namespace ts
