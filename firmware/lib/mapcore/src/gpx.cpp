#include "gpx.h"

#include <stdlib.h>
#include <string.h>

namespace ts {

namespace {
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

const char *localName(const char *s) {
  const char *c = strrchr(s, ':');
  return c ? c + 1 : s;
}

bool parseCoord(const char *s, double lo, double hi, double &out) {
  char *end = nullptr;
  double d = strtod(s, &end);
  if (end == s) return false;
  while (*end && isSpace(*end)) end++;
  if (*end) return false;
  if (!(d >= lo && d <= hi)) return false;  // also rejects NaN
  out = d;
  return true;
}

int putUtf8(uint32_t cp, char *out) {
  if (cp < 0x80) {
    out[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (char)(0xC0 | (cp >> 6));
    out[1] = (char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (char)(0xF0 | (cp >> 18));
  out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}
}  // namespace

void GpxParser::reset() {
  st_ = Text;
  tokLen_ = valLen_ = bangLen_ = 0;
  tok_[0] = val_[0] = 0;
  quote_ = 0;
  declDepth_ = 0;
  last1_ = last2_ = 0;
  depth_ = 0;
  extDepth_ = 0;
  haveLat_ = haveLon_ = false;
  wValid_ = false;
  nameLen_ = 0;
  name_[0] = 0;
  kindLen_ = 0;
  kind_[0] = 0;
  capture_ = 0;
  entLen_ = -1;
  points_ = waypoints_ = bad_ = 0;
}

void GpxParser::feed(const char *data, size_t n) {
  for (size_t i = 0; i < n; i++) feed(data[i]);
}

void GpxParser::appendName(char c) {
  if (capture_ == 2) {
    if (kindLen_ < kKindMax) {
      kind_[kindLen_++] = c;
      kind_[kindLen_] = 0;
    }
    return;
  }
  if (nameLen_ < kNameMax) {
    name_[nameLen_++] = c;
    name_[nameLen_] = 0;
  }
}

void GpxParser::textChar(char c) {
  if (!capture_) return;
  if (entLen_ >= 0) {
    if (c == ';') {
      ent_[entLen_] = 0;
      uint32_t cp = 0;
      if (!strcmp(ent_, "amp")) cp = '&';
      else if (!strcmp(ent_, "lt")) cp = '<';
      else if (!strcmp(ent_, "gt")) cp = '>';
      else if (!strcmp(ent_, "quot")) cp = '"';
      else if (!strcmp(ent_, "apos")) cp = '\'';
      else if (ent_[0] == '#') cp = (uint32_t)((ent_[1] == 'x' || ent_[1] == 'X') ? strtoul(ent_ + 2, nullptr, 16) : strtoul(ent_ + 1, nullptr, 10));
      if (cp == 0 || cp > 0x10FFFF) cp = '?';
      char u[4];
      int k = putUtf8(cp, u);
      for (int i = 0; i < k; i++) appendName(u[i]);
      entLen_ = -1;
    } else if (entLen_ < (int)sizeof(ent_) - 1) {
      ent_[entLen_++] = c;
    } else {
      entLen_ = -1;  // not an entity after all; drop it
    }
    return;
  }
  if (c == '&') {
    entLen_ = 0;
    return;
  }
  appendName(c);
}

void GpxParser::feed(char c) {
  switch (st_) {
    case Text:
      if (c == '<') st_ = Lt;
      else textChar(c);
      break;
    case Lt:
      tokLen_ = 0;
      if (c == '/') {
        st_ = EndName;
      } else if (c == '!') {
        st_ = Bang;
        bangLen_ = 0;
      } else if (c == '?') {
        st_ = Pi;
        last1_ = 0;
      } else {
        st_ = Name;
        tok_[tokLen_++] = c;
        tok_[tokLen_] = 0;
      }
      break;
    case Name:
      if (isSpace(c) || c == '>' || c == '/') {
        openElement();
        if (c == '>') {
          finishStartTag(false);
          st_ = Text;
        } else {
          st_ = c == '/' ? SlashEnd : Attrs;
        }
      } else if (tokLen_ < kTokMax - 1) {
        tok_[tokLen_++] = c;
        tok_[tokLen_] = 0;
      }
      break;
    case Attrs:
      if (c == '>') {
        finishStartTag(false);
        st_ = Text;
      } else if (c == '/') {
        st_ = SlashEnd;
      } else if (!isSpace(c)) {
        tokLen_ = 0;
        tok_[tokLen_++] = c;
        tok_[tokLen_] = 0;
        st_ = AttrName;
      }
      break;
    case AttrName:
      if (c == '=' || isSpace(c)) {
        st_ = AttrEq;
      } else if (c == '>') {  // valueless attribute, not valid XML; tolerate
        finishStartTag(false);
        st_ = Text;
      } else if (tokLen_ < kTokMax - 1) {
        tok_[tokLen_++] = c;
        tok_[tokLen_] = 0;
      }
      break;
    case AttrEq:
      if (c == '"' || c == '\'') {
        quote_ = c;
        valLen_ = 0;
        val_[0] = 0;
        st_ = AttrVal;
      } else if (c == '>') {
        finishStartTag(false);
        st_ = Text;
      }
      break;
    case AttrVal:
      if (c == quote_) {
        attribute();
        st_ = Attrs;
      } else if (valLen_ < kTokMax - 1) {
        val_[valLen_++] = c;
        val_[valLen_] = 0;
      }
      break;
    case SlashEnd:
      if (c == '>') {
        finishStartTag(true);
        st_ = Text;
      }
      break;
    case EndName:
      if (c == '>') {
        closeElement();
        st_ = Text;
      } else if (isSpace(c)) {
        st_ = EndTail;
      } else if (tokLen_ < kTokMax - 1) {
        tok_[tokLen_++] = c;
        tok_[tokLen_] = 0;
      }
      break;
    case EndTail:
      if (c == '>') {
        closeElement();
        st_ = Text;
      }
      break;
    case Bang:
      bang_[bangLen_++] = c;
      if (bangLen_ == 2 && bang_[0] == '-' && bang_[1] == '-') {
        st_ = Comment;
        last1_ = last2_ = 0;
      } else if (bangLen_ == 7 && !memcmp(bang_, "[CDATA[", 7)) {
        st_ = Cdata;
        last1_ = last2_ = 0;
      } else if ((bangLen_ <= 2 && bang_[0] == '-') || (bangLen_ < 7 && !memcmp(bang_, "[CDATA[", bangLen_))) {
        // still a possible prefix
      } else {
        st_ = Decl;  // DOCTYPE or other declaration
        declDepth_ = 0;
        for (int i = 0; i < bangLen_; i++) {
          if (bang_[i] == '[') declDepth_++;
          if (bang_[i] == ']') declDepth_--;
          if (bang_[i] == '>' && declDepth_ <= 0) st_ = Text;
        }
      }
      break;
    case Comment:
      if (c == '>' && last1_ == '-' && last2_ == '-') st_ = Text;
      last2_ = last1_;
      last1_ = c;
      break;
    case Cdata:
      if (c == '>' && last1_ == ']' && last2_ == ']') {
        // the two ']' were appended as text; take them back
        if (capture_ == 1 && nameLen_ >= 2) {
          nameLen_ -= 2;
          name_[nameLen_] = 0;
        } else if (capture_ == 2 && kindLen_ >= 2) {
          kindLen_ -= 2;
          kind_[kindLen_] = 0;
        }
        st_ = Text;
      } else if (capture_) {
        appendName(c);
      }
      last2_ = last1_;
      last1_ = c;
      break;
    case Decl:
      if (c == '[') declDepth_++;
      else if (c == ']') declDepth_--;
      else if (c == '>' && declDepth_ <= 0) st_ = Text;
      break;
    case Pi:
      if (c == '>' && last1_ == '?') st_ = Text;
      last1_ = c;
      break;
  }
}

void GpxParser::openElement() {
  const char *n = localName(tok_);
  Elem e = EOther;
  Elem p = top();
  if (extDepth_ == 0) {
    if (!strcmp(n, "gpx") && depth_ == 0) e = EGpx;
    else if (!strcmp(n, "trk") && p == EGpx) e = ETrk;
    else if (!strcmp(n, "trkseg") && p == ETrk) e = ETrkseg;
    else if (!strcmp(n, "trkpt") && p == ETrkseg) e = ETrkpt;
    else if (!strcmp(n, "rte") && p == EGpx) e = ERte;
    else if (!strcmp(n, "rtept") && p == ERte) e = ERtept;
    else if (!strcmp(n, "wpt") && p == EGpx) e = EWpt;
    else if (!strcmp(n, "name") && p == EWpt) e = EName;
    else if ((!strcmp(n, "type") || !strcmp(n, "sym") || !strcmp(n, "desc")) && p == EWpt) e = EKind;
    else if (!strcmp(n, "extensions")) e = EExt;
  }
  if (depth_ < kMaxDepth) stack_[depth_] = e;
  depth_++;
  if (e == EExt) extDepth_ = depth_;
  if (e == ETrkpt || e == ERtept || e == EWpt) haveLat_ = haveLon_ = false;
}

void GpxParser::attribute() {
  Elem e = top();
  if (e != ETrkpt && e != ERtept && e != EWpt) return;
  const char *n = localName(tok_);
  if (!strcmp(n, "lat")) haveLat_ = parseCoord(val_, -90.0, 90.0, lat_);
  else if (!strcmp(n, "lon")) haveLon_ = parseCoord(val_, -180.0, 180.0, lon_);
}

void GpxParser::finishStartTag(bool selfClosing) {
  Elem e = top();
  if (e == ETrkseg) sink_.onSegmentStart(GpxPointKind::Track);
  else if (e == ERte) sink_.onSegmentStart(GpxPointKind::Route);
  else if (e == ETrkpt || e == ERtept) {
    if (haveLat_ && haveLon_) {
      sink_.onPoint(e == ETrkpt ? GpxPointKind::Track : GpxPointKind::Route, lat_, lon_);
      points_++;
    } else {
      bad_++;
    }
  } else if (e == EWpt) {
    wValid_ = haveLat_ && haveLon_;
    wLat_ = lat_;
    wLon_ = lon_;
    nameLen_ = 0;
    name_[0] = 0;
    kindLen_ = 0;
    kind_[0] = 0;
    if (!wValid_) bad_++;
  } else if (e == EName) {
    capture_ = 1;
    entLen_ = -1;
  } else if (e == EKind) {
    if (kindLen_ > 0 && kindLen_ < kKindMax) {  // several of type/sym/desc: join with a space
      kind_[kindLen_++] = ' ';
      kind_[kindLen_] = 0;
    }
    capture_ = 2;
    entLen_ = -1;
  }
  if (selfClosing) closeElement();
}

void GpxParser::closeElement() {
  if (depth_ == 0) return;
  Elem e = top();
  if (extDepth_ == depth_) extDepth_ = 0;
  depth_--;
  if (e == EName || e == EKind) {
    capture_ = 0;
  } else if (e == EWpt && wValid_) {
    // trim surrounding whitespace of the name
    char *s = name_;
    while (*s && isSpace(*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isSpace(end[-1])) *--end = 0;
    char *k = kind_;
    while (*k && isSpace(*k)) k++;
    sink_.onWaypoint(wLat_, wLon_, s, k);
    waypoints_++;
    wValid_ = false;
  }
}

// ------------------------------------------------------------ ASCII folding
namespace {
// Latin-1 Supplement U+00C0..U+00FF
const char kLatin1[] =
    "AAAAAAACEEEEIIII"   // C0-CF (C6 AE -> A)
    "DNOOOOO*OUUUUYTs"   // D0-DF
    "aaaaaaaceeeeiiii"   // E0-EF
    "dnooooo/ouuuuyty";  // F0-FF

char foldCodepoint(uint32_t cp) {
  if (cp >= 0x20 && cp < 0x7F) return (char)cp;
  if (cp >= 0xC0 && cp <= 0xFF) return kLatin1[cp - 0xC0];
  // Latin Extended-A U+0100..U+017F: pairs upper/lower, coarse base letters
  if (cp >= 0x100 && cp <= 0x17F) {
    static const char ext[] =
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    uint32_t i = cp - 0x100;
    return i < sizeof(ext) - 1 ? ext[i] : '?';
  }
  if (cp == 0x1A0) return 'O';  // O horn
  if (cp == 0x1A1) return 'o';
  if (cp == 0x1AF) return 'U';  // U horn
  if (cp == 0x1B0) return 'u';
  // Vietnamese block U+1EA0..U+1EF9, alternating upper/lower
  if (cp >= 0x1EA0 && cp <= 0x1EF9) {
    bool lower = (cp & 1) != 0;
    char base;
    if (cp <= 0x1EB7) base = 'A';
    else if (cp <= 0x1EC7) base = 'E';
    else if (cp <= 0x1ECB) base = 'I';
    else if (cp <= 0x1EE3) base = 'O';
    else if (cp <= 0x1EF1) base = 'U';
    else base = 'Y';
    return lower ? (char)(base + 32) : base;
  }
  // combining diacritics U+0300..U+036F: drop
  if (cp >= 0x300 && cp <= 0x36F) return 0;
  if (cp == 0x2018 || cp == 0x2019) return '\'';
  if (cp == 0x201C || cp == 0x201D) return '"';
  if (cp == 0x2013 || cp == 0x2014) return '-';
  if (cp == '\t' || cp == '\n' || cp == '\r' || cp == 0xA0) return ' ';
  return '?';
}
}  // namespace

void foldToAscii(const char *src, char *dst, size_t cap) {
  if (cap == 0) return;
  size_t o = 0;
  const unsigned char *s = (const unsigned char *)src;
  while (*s && o + 1 < cap) {
    uint32_t cp;
    int extra;
    if (*s < 0x80) {
      cp = *s;
      extra = 0;
    } else if ((*s & 0xE0) == 0xC0) {
      cp = *s & 0x1F;
      extra = 1;
    } else if ((*s & 0xF0) == 0xE0) {
      cp = *s & 0x0F;
      extra = 2;
    } else if ((*s & 0xF8) == 0xF0) {
      cp = *s & 0x07;
      extra = 3;
    } else {
      s++;
      dst[o++] = '?';
      continue;
    }
    s++;
    bool bad = false;
    for (int i = 0; i < extra; i++) {
      if ((*s & 0xC0) != 0x80) {
        bad = true;
        break;
      }
      cp = (cp << 6) | (*s & 0x3F);
      s++;
    }
    char c = bad ? '?' : foldCodepoint(cp);
    if (c) dst[o++] = c;
  }
  dst[o] = 0;
}

}  // namespace ts
