#include "tile_cache.h"

#include <stdlib.h>
#include <string.h>

namespace ts {

TileCache::~TileCache() {
  if (free_) free_(slab_);
  delete[] slots_;
}

bool TileCache::init(int entries, SlabAlloc alloc, SlabFree freeFn) {
  if (slab_ && free_) free_(slab_);
  delete[] slots_;
  slab_ = nullptr;
  slots_ = nullptr;
  n_ = 0;
  free_ = freeFn;
  // Try the requested size, then halve until something fits.
  while (entries >= 4) {
    slab_ = (uint8_t *)alloc((size_t)entries * kTileRawBytes);
    if (slab_) break;
    entries /= 2;
  }
  if (!slab_) return false;
  n_ = entries;
  slots_ = new Slot[n_];
  clear();
  return true;
}

bool TileCache::contains(uint32_t z, uint32_t x, uint32_t y) const {
  for (int i = 0; i < n_; i++)
    if (slots_[i].used && slots_[i].z == z && slots_[i].x == x && slots_[i].y == y) return true;
  return false;
}

bool TileCache::touch(uint32_t z, uint32_t x, uint32_t y) {
  for (int i = 0; i < n_; i++)
    if (slots_[i].used && slots_[i].z == z && slots_[i].x == x && slots_[i].y == y) {
      slots_[i].lastUse = ++tick_;
      return true;
    }
  return false;
}

int TileCache::victimSlot() {
  int victim = 0;
  uint32_t oldest = 0xFFFFFFFFu;
  for (int i = 0; i < n_; i++) {
    uint32_t age = slots_[i].used ? slots_[i].lastUse : 0;
    if (age < oldest) {
      oldest = age;
      victim = i;
    }
  }
  return victim;
}

TileStatus TileCache::prefetch(TpkReader &pack, uint32_t z, uint32_t x, uint32_t y, const volatile bool *abort) {
  if (n_ == 0 || !pack.isOpen()) return TileStatus::Missing;
  if (contains(z, x, y)) return TileStatus::Ok;
  const int v = victimSlot();
  Slot &s = slots_[v];
  s.used = false;  // the slot is being overwritten
  TileStatus st = pack.readTileAbortable(z, x, y, slab_ + (size_t)v * kTileRawBytes, abort);
  if (st == TileStatus::Aborted) return st;
  s = {z, x, y, ++tick_, st, true};
  prefetched++;
  return st;
}

void TileCache::clear() {
  for (int i = 0; i < n_; i++) slots_[i].used = false;
  tick_ = 0;
}

const uint8_t *TileCache::get(TpkReader &pack, uint32_t z, uint32_t x, uint32_t y, TileStatus *status) {
  tick_++;
  int victim = 0;
  uint32_t oldest = 0xFFFFFFFFu;
  for (int i = 0; i < n_; i++) {
    Slot &s = slots_[i];
    if (s.used && s.z == z && s.x == x && s.y == y) {
      s.lastUse = tick_;
      hits++;
      if (status) *status = s.status;
      return s.status == TileStatus::Ok ? slab_ + (size_t)i * kTileRawBytes : nullptr;
    }
    uint32_t age = s.used ? s.lastUse : 0;
    if (age < oldest) {
      oldest = age;
      victim = i;
    }
  }
  misses++;
  if (n_ == 0) {
    if (status) *status = TileStatus::Corrupt;
    return nullptr;
  }
  Slot &s = slots_[victim];
  uint8_t *dst = slab_ + (size_t)victim * kTileRawBytes;
  const uint32_t t0 = clock_ ? clock_() : 0;
  TileStatus st = pack.isOpen() ? pack.readTile(z, x, y, dst) : TileStatus::Missing;
  decodes++;
  if (clock_) decodeMs += clock_() - t0;
  s = {z, x, y, tick_, st, true};
  if (status) *status = st;
  return st == TileStatus::Ok ? dst : nullptr;
}

}  // namespace ts
