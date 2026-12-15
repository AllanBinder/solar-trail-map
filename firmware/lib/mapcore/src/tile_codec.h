// Tile payload codecs, per tools/FORMAT.md (TPK1, frozen 2026-11-25):
//   compression 0 = none (16384 raw bytes), 1 = RLU (Run, Literal, Up).
// The decoder is streaming: it pulls payload bytes from a ByteSource and hands
// out finished 64-byte rows, so its only state is one row buffer.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ts {

enum : uint8_t { kCompNone = 0, kCompRLU = 1 };

constexpr uint32_t kTileRawBytes = 16384;
constexpr uint32_t kTileRowBytes = 64;
constexpr uint32_t kTileMaxPayload = kTileRawBytes + 256;  // RLU worst case is +128

class ByteSource {
 public:
  virtual ~ByteSource() {}
  virtual int next() = 0;  // 0..255, or -1 at end / on error
};

class MemSource : public ByteSource {
 public:
  MemSource(const uint8_t *p, uint32_t n) : p_(p), n_(n) {}
  int next() override { return pos_ < n_ ? p_[pos_++] : -1; }
  uint32_t consumed() const { return pos_; }

 private:
  const uint8_t *p_;
  uint32_t n_;
  uint32_t pos_ = 0;
};

typedef void (*RowSink)(int rowIndex, const uint8_t *row64, void *user);

// Decodes one tile. Returns false on a corrupt payload (caller renders the
// tile as missing). Emits rows 0..255 in order.
bool rluDecode(ByteSource &src, RowSink sink, void *user);
bool rawDecode(ByteSource &src, RowSink sink, void *user);

// Convenience: decode into a 16384-byte tile buffer.
bool decodeTile(uint8_t compression, ByteSource &src, uint8_t *out);

// Encoder (host tools and tests only; the converter has its own). Returns the
// payload length, or 0 if cap is too small. cap >= kTileMaxPayload is always
// enough.
size_t rluEncode(const uint8_t *raw, uint8_t *out, size_t cap);

}  // namespace ts
