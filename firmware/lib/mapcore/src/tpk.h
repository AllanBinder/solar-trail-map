// TPK1 map pack reader (tools/FORMAT.md). Binary searches the (z, x, y)
// sorted index, either from a RAM copy (small packs) or straight from the
// file, and streams tile payloads through the decoder with a small read buffer.
#pragma once

#include <stdint.h>

#include <vector>

#include "tile_codec.h"

namespace ts {

// Random access to one file. Implemented over stdio on the host and over
// LittleFS on the device.
class RandomAccessFile {
 public:
  virtual ~RandomAccessFile() {}
  virtual uint32_t size() const = 0;
  virtual bool readAt(uint32_t offset, void *dst, uint32_t n) = 0;
};

// An in-memory file (tests).
class MemFile : public RandomAccessFile {
 public:
  explicit MemFile(std::vector<uint8_t> data) : d_(std::move(data)) {}
  uint32_t size() const override { return (uint32_t)d_.size(); }
  bool readAt(uint32_t off, void *dst, uint32_t n) override;
  uint32_t reads = 0;  // count of readAt calls, for tests

 private:
  std::vector<uint8_t> d_;
};

struct TpkHeader {
  uint16_t version = 0;
  uint8_t tileSizeLog2 = 0;
  uint8_t bpp = 0;
  uint8_t compression = 0;
  uint8_t minZoom = 0;
  uint8_t maxZoom = 0;
  uint32_t tileCount = 0;
  int32_t minLatE7 = 0, minLonE7 = 0, maxLatE7 = 0, maxLonE7 = 0;
};

struct TpkIndexEntry {
  uint32_t z, x, y, offset;
};

// Aborted: a prefetch decode was abandoned for a button press (never cached).
enum class TileStatus : uint8_t { Ok, Missing, Corrupt, Aborted };

enum class TpkOpenError : uint8_t { None, Io, BadMagic, BadVersion, Unsupported, Truncated };

class TpkReader {
 public:
  ~TpkReader() { close(); }

  // Takes ownership of f (deleted on close). indexRamLimit: load the index into
  // RAM if it is at most this many bytes.
  TpkOpenError open(RandomAccessFile *f, uint32_t indexRamLimit);
  void close();
  bool isOpen() const { return file_ != nullptr; }

  const TpkHeader &header() const { return hdr_; }
  bool indexInRam() const { return !index_.empty(); }
  // Bit z set if at least one tile of zoom z exists (z < 32).
  uint32_t zoomMask() const { return zoomMask_; }
  bool hasZoom(int z) const { return z >= 0 && z < 32 && (zoomMask_ >> z) & 1u; }
  // Next present zoom above/below z, or -1.
  int nextZoom(int z, int dir) const;

  // Index lookup. Returns true and the record offset if the tile is present.
  bool find(uint32_t z, uint32_t x, uint32_t y, uint32_t *offset);
  // Decode a tile into a 16384-byte buffer.
  TileStatus readTile(uint32_t z, uint32_t x, uint32_t y, uint8_t *out);
  // Stream a tile's rows to a sink without a tile buffer. abort (optional):
  // checked before every 512-byte read; when it is set the decode stops and
  // the result is TileStatus::Aborted (nothing is wrong with the tile).
  TileStatus streamTile(uint32_t z, uint32_t x, uint32_t y, RowSink sink, void *user,
                        const volatile bool *abort = nullptr);
  // readTile() that can be abandoned the same way (tile prefetch, 1.3.1).
  TileStatus readTileAbortable(uint32_t z, uint32_t x, uint32_t y, uint8_t *out, const volatile bool *abort);

 private:
  bool entryAt(uint32_t i, TpkIndexEntry &e);
  int64_t lowerBound(uint32_t z, uint32_t x, uint32_t y);

  RandomAccessFile *file_ = nullptr;
  TpkHeader hdr_;
  std::vector<TpkIndexEntry> index_;
  uint32_t zoomMask_ = 0;
};

// Pack writer for the host test generator (not used on the device).
struct TpkTileIn {
  uint32_t z, x, y;
  std::vector<uint8_t> raw;  // 16384 bytes
};
std::vector<uint8_t> buildTpk(std::vector<TpkTileIn> tiles, uint8_t compression, int32_t minLatE7,
                              int32_t minLonE7, int32_t maxLatE7, int32_t maxLonE7);

}  // namespace ts
