#include "tile_codec.h"

#include <string.h>

namespace ts {

bool rluDecode(ByteSource &src, RowSink sink, void *user) {
  uint8_t row[kTileRowBytes];
  uint32_t pos = 0;
  while (pos < kTileRawBytes) {
    int b = src.next();
    if (b < 0) return false;
    uint32_t n;
    int kind;  // 0 literal, 2 run, 3 up
    uint8_t v = 0;
    if (b < 0x80) {
      n = (uint32_t)b + 1;
      kind = 0;
    } else {
      kind = b >> 6;
      if ((b & 0x3F) == 0x3F) {
        int lo = src.next(), hi = src.next();
        if (lo < 0 || hi < 0) return false;
        n = (uint32_t)lo | ((uint32_t)hi << 8);
      } else {
        n = (uint32_t)(b & 0x3F) + (kind == 2 ? 3 : 1);
      }
      if (kind == 2) {
        int t = src.next();
        if (t < 0) return false;
        v = (uint8_t)t;
      } else if (pos < kTileRowBytes) {
        return false;  // UP before a full row exists
      }
    }
    if (n == 0 || pos + n > kTileRawBytes) return false;
    while (n--) {
      uint8_t *cell = &row[pos & 63];
      if (kind == 0) {
        int t = src.next();
        if (t < 0) return false;
        *cell = (uint8_t)t;
      } else if (kind == 2) {
        *cell = v;
      }
      // kind 3 (UP): the cell still holds the byte from the row above.
      pos++;
      if ((pos & 63) == 0 && sink) sink((int)(pos >> 6) - 1, row, user);
    }
  }
  return true;
}

bool rawDecode(ByteSource &src, RowSink sink, void *user) {
  uint8_t row[kTileRowBytes];
  for (int r = 0; r < 256; r++) {
    for (uint32_t i = 0; i < kTileRowBytes; i++) {
      int t = src.next();
      if (t < 0) return false;
      row[i] = (uint8_t)t;
    }
    if (sink) sink(r, row, user);
  }
  return true;
}

namespace {
void copyRow(int rowIndex, const uint8_t *row, void *user) {
  memcpy((uint8_t *)user + rowIndex * kTileRowBytes, row, kTileRowBytes);
}
}  // namespace

bool decodeTile(uint8_t compression, ByteSource &src, uint8_t *out) {
  switch (compression) {
    case kCompNone:
      return rawDecode(src, copyRow, out);
    case kCompRLU:
      return rluDecode(src, copyRow, out);
    default:
      return false;
  }
}

// ------------------------------------------------------------------ encoder
namespace {
struct Out {
  Out(uint8_t *buf, size_t c) : p(buf), cap(c) {}
  uint8_t *p;
  size_t cap;
  size_t n = 0;
  bool ok = true;
  void put(uint8_t b) {
    if (n < cap) p[n++] = b;
    else ok = false;
  }
};

void flushLiteral(Out &o, const uint8_t *raw, uint32_t start, uint32_t end) {
  while (start < end) {
    uint32_t n = end - start;
    if (n > 128) n = 128;
    o.put((uint8_t)(n - 1));
    for (uint32_t i = 0; i < n; i++) o.put(raw[start + i]);
    start += n;
  }
}
}  // namespace

size_t rluEncode(const uint8_t *raw, uint8_t *out, size_t cap) {
  Out o(out, cap);
  const uint32_t N = kTileRawBytes;
  uint32_t pos = 0, litStart = 0;
  while (pos < N) {
    uint32_t run = 1;
    while (pos + run < N && run < 65535 && raw[pos + run] == raw[pos]) run++;
    uint32_t up = 0;
    if (pos >= 64) {
      while (pos + up < N && up < 65535 && raw[pos + up] == raw[pos + up - 64]) up++;
    }
    if (up >= 2 && up >= run) {
      flushLiteral(o, raw, litStart, pos);
      if (up <= 63) {
        o.put((uint8_t)(0xC0 | (up - 1)));
      } else {
        o.put(0xFF);
        o.put((uint8_t)(up & 0xFF));
        o.put((uint8_t)(up >> 8));
      }
      pos += up;
      litStart = pos;
    } else if (run >= 3) {
      flushLiteral(o, raw, litStart, pos);
      if (run <= 65) {
        o.put((uint8_t)(0x80 | (run - 3)));
      } else {
        o.put(0xBF);
        o.put((uint8_t)(run & 0xFF));
        o.put((uint8_t)(run >> 8));
      }
      o.put(raw[pos]);
      pos += run;
      litStart = pos;
    } else {
      pos++;
    }
  }
  flushLiteral(o, raw, litStart, pos);
  return o.ok ? o.n : 0;
}

}  // namespace ts
