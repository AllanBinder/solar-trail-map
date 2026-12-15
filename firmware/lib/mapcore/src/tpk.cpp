#include "tpk.h"

#include <string.h>

#include <algorithm>
#include <map>

namespace ts {

namespace {
uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
void wr16(std::vector<uint8_t> &v, uint16_t x) {
  v.push_back(x & 0xFF);
  v.push_back(x >> 8);
}
void wr32(std::vector<uint8_t> &v, uint32_t x) {
  for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xFF);
}
bool lessKey(uint32_t az, uint32_t ax, uint32_t ay, uint32_t bz, uint32_t bx, uint32_t by) {
  if (az != bz) return az < bz;
  if (ax != bx) return ax < bx;
  return ay < by;
}

// Buffered sequential reader over a RandomAccessFile, bounded to one payload.
class FileByteSource : public ByteSource {
 public:
  FileByteSource(RandomAccessFile *f, uint32_t off, uint32_t len, const volatile bool *abort)
      : f_(f), off_(off), end_(off + len), abort_(abort) {}
  bool aborted() const { return aborted_; }
  int next() override {
    if (bufPos_ >= bufLen_) {
      if (off_ >= end_) return -1;
      if (abort_ && *abort_) {
        aborted_ = true;
        off_ = end_;
        return -1;
      }
      uint32_t n = end_ - off_;
      if (n > sizeof(buf_)) n = sizeof(buf_);
      if (!f_->readAt(off_, buf_, n)) {
        off_ = end_;
        return -1;
      }
      off_ += n;
      bufLen_ = n;
      bufPos_ = 0;
    }
    return buf_[bufPos_++];
  }

 private:
  RandomAccessFile *f_;
  uint32_t off_, end_;
  const volatile bool *abort_;
  bool aborted_ = false;
  uint8_t buf_[512];
  uint32_t bufLen_ = 0, bufPos_ = 0;
};

void copyRow(int r, const uint8_t *row, void *user) {
  memcpy((uint8_t *)user + r * kTileRowBytes, row, kTileRowBytes);
}
}  // namespace

bool MemFile::readAt(uint32_t off, void *dst, uint32_t n) {
  reads++;
  if ((uint64_t)off + n > d_.size()) return false;
  memcpy(dst, d_.data() + off, n);
  return true;
}

TpkOpenError TpkReader::open(RandomAccessFile *f, uint32_t indexRamLimit) {
  close();
  if (!f) return TpkOpenError::Io;
  uint8_t h[32];
  if (f->size() < 32 || !f->readAt(0, h, 32)) {
    delete f;
    return TpkOpenError::Io;
  }
  if (memcmp(h, "TPK1", 4) != 0) {
    delete f;
    return TpkOpenError::BadMagic;
  }
  TpkHeader hd;
  hd.version = rd16(h + 4);
  hd.tileSizeLog2 = h[6];
  hd.bpp = h[7];
  hd.compression = h[8];
  hd.minZoom = h[9];
  hd.maxZoom = h[10];
  hd.tileCount = rd32(h + 12);
  hd.minLatE7 = (int32_t)rd32(h + 16);
  hd.minLonE7 = (int32_t)rd32(h + 20);
  hd.maxLatE7 = (int32_t)rd32(h + 24);
  hd.maxLonE7 = (int32_t)rd32(h + 28);
  if (hd.version != 1) {
    delete f;
    return TpkOpenError::BadVersion;
  }
  if (hd.tileSizeLog2 != 8 || hd.bpp != 2 || (hd.compression != kCompNone && hd.compression != kCompRLU)) {
    delete f;
    return TpkOpenError::Unsupported;
  }
  if (32ull + 16ull * hd.tileCount > f->size()) {
    delete f;
    return TpkOpenError::Truncated;
  }
  file_ = f;
  hdr_ = hd;
  if (hd.tileCount > 0 && 16ull * hd.tileCount <= indexRamLimit) {
    index_.resize(hd.tileCount);
    std::vector<uint8_t> raw(16u * hd.tileCount);
    if (!f->readAt(32, raw.data(), (uint32_t)raw.size())) {
      close();
      return TpkOpenError::Io;
    }
    for (uint32_t i = 0; i < hd.tileCount; i++) {
      const uint8_t *p = raw.data() + 16 * i;
      index_[i] = {rd32(p), rd32(p + 4), rd32(p + 8), rd32(p + 12)};
    }
  }
  // Which zooms are actually present (the header range may have gaps).
  zoomMask_ = 0;
  for (int z = hd.minZoom; z <= hd.maxZoom && z < 32; z++) {
    int64_t i = lowerBound((uint32_t)z, 0, 0);
    TpkIndexEntry e;
    if (i >= 0 && (uint32_t)i < hd.tileCount && entryAt((uint32_t)i, e) && e.z == (uint32_t)z) zoomMask_ |= 1u << z;
  }
  return TpkOpenError::None;
}

void TpkReader::close() {
  delete file_;
  file_ = nullptr;
  index_.clear();
  index_.shrink_to_fit();
  zoomMask_ = 0;
  hdr_ = TpkHeader();
}

int TpkReader::nextZoom(int z, int dir) const {
  for (int k = z + dir; k >= 0 && k < 32; k += dir)
    if (hasZoom(k)) return k;
  return -1;
}

bool TpkReader::entryAt(uint32_t i, TpkIndexEntry &e) {
  if (!index_.empty()) {
    e = index_[i];
    return true;
  }
  uint8_t p[16];
  if (!file_->readAt(32 + 16 * i, p, 16)) return false;
  e = {rd32(p), rd32(p + 4), rd32(p + 8), rd32(p + 12)};
  return true;
}

int64_t TpkReader::lowerBound(uint32_t z, uint32_t x, uint32_t y) {
  uint32_t lo = 0, hi = hdr_.tileCount;
  while (lo < hi) {
    uint32_t mid = lo + (hi - lo) / 2;
    TpkIndexEntry e;
    if (!entryAt(mid, e)) return -1;
    if (lessKey(e.z, e.x, e.y, z, x, y)) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

bool TpkReader::find(uint32_t z, uint32_t x, uint32_t y, uint32_t *offset) {
  if (!file_ || hdr_.tileCount == 0) return false;
  int64_t i = lowerBound(z, x, y);
  if (i < 0 || (uint32_t)i >= hdr_.tileCount) return false;
  TpkIndexEntry e;
  if (!entryAt((uint32_t)i, e)) return false;
  if (e.z != z || e.x != x || e.y != y) return false;
  if (offset) *offset = e.offset;
  return true;
}

TileStatus TpkReader::streamTile(uint32_t z, uint32_t x, uint32_t y, RowSink sink, void *user,
                                 const volatile bool *abort) {
  uint32_t off;
  if (!find(z, x, y, &off)) return TileStatus::Missing;
  uint8_t lenb[4];
  if ((uint64_t)off + 4 > file_->size() || !file_->readAt(off, lenb, 4)) return TileStatus::Corrupt;
  uint32_t len = rd32(lenb);
  if (len == 0 || len > kTileMaxPayload || (uint64_t)off + 4 + len > file_->size()) return TileStatus::Corrupt;
  FileByteSource src(file_, off + 4, len, abort);
  bool ok = hdr_.compression == kCompRLU ? rluDecode(src, sink, user) : rawDecode(src, sink, user);
  if (src.aborted()) return TileStatus::Aborted;
  return ok ? TileStatus::Ok : TileStatus::Corrupt;
}

TileStatus TpkReader::readTile(uint32_t z, uint32_t x, uint32_t y, uint8_t *out) {
  return streamTile(z, x, y, copyRow, out);
}

TileStatus TpkReader::readTileAbortable(uint32_t z, uint32_t x, uint32_t y, uint8_t *out,
                                        const volatile bool *abort) {
  return streamTile(z, x, y, copyRow, out, abort);
}

std::vector<uint8_t> buildTpk(std::vector<TpkTileIn> tiles, uint8_t compression, int32_t minLatE7,
                              int32_t minLonE7, int32_t maxLatE7, int32_t maxLonE7) {
  std::sort(tiles.begin(), tiles.end(), [](const TpkTileIn &a, const TpkTileIn &b) {
    return lessKey(a.z, a.x, a.y, b.z, b.x, b.y);
  });
  uint8_t minZ = 255, maxZ = 0;
  for (auto &t : tiles) {
    minZ = std::min<uint8_t>(minZ, (uint8_t)t.z);
    maxZ = std::max<uint8_t>(maxZ, (uint8_t)t.z);
  }
  if (tiles.empty()) minZ = maxZ = 0;
  std::vector<uint8_t> out;
  out.insert(out.end(), {'T', 'P', 'K', '1'});
  wr16(out, 1);
  out.push_back(8);
  out.push_back(2);
  out.push_back(compression);
  out.push_back(minZ);
  out.push_back(maxZ);
  out.push_back(0);
  wr32(out, (uint32_t)tiles.size());
  wr32(out, (uint32_t)minLatE7);
  wr32(out, (uint32_t)minLonE7);
  wr32(out, (uint32_t)maxLatE7);
  wr32(out, (uint32_t)maxLonE7);
  const size_t indexAt = out.size();
  out.resize(indexAt + 16 * tiles.size());
  std::map<std::vector<uint8_t>, uint32_t> dedup;  // identical tiles stored once
  std::vector<uint8_t> payload(kTileMaxPayload);
  for (size_t i = 0; i < tiles.size(); i++) {
    uint32_t off;
    auto it = dedup.find(tiles[i].raw);
    if (it != dedup.end()) {
      off = it->second;
    } else {
      off = (uint32_t)out.size();
      size_t n;
      if (compression == kCompRLU) {
        n = rluEncode(tiles[i].raw.data(), payload.data(), payload.size());
      } else {
        n = kTileRawBytes;
        memcpy(payload.data(), tiles[i].raw.data(), n);
      }
      wr32(out, (uint32_t)n);
      out.insert(out.end(), payload.begin(), payload.begin() + n);
      dedup[tiles[i].raw] = off;
    }
    uint8_t *e = out.data() + indexAt + 16 * i;
    uint32_t vals[4] = {tiles[i].z, tiles[i].x, tiles[i].y, off};
    for (int k = 0; k < 4; k++)
      for (int b = 0; b < 4; b++) e[4 * k + b] = (vals[k] >> (8 * b)) & 0xFF;
  }
  return out;
}

}  // namespace ts
