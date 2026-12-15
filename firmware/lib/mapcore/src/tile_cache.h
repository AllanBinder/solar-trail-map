// LRU cache of decoded 2 bpp tiles. One contiguous slab of N x 16 KB (PSRAM on
// the device). Missing and corrupt tiles are cached too (as a status, no
// pixels) so the index is not searched again on every redraw.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "tpk.h"

namespace ts {

typedef void *(*SlabAlloc)(size_t bytes);
typedef void (*SlabFree)(void *p);

class TileCache {
 public:
  TileCache() {}
  ~TileCache();
  // Returns false if the slab could not be allocated.
  bool init(int entries, SlabAlloc alloc, SlabFree freeFn);
  void clear();  // forget everything (pack changed)

  // Tile pixels (16384 bytes) or nullptr if missing/corrupt; status says which.
  const uint8_t *get(TpkReader &pack, uint32_t z, uint32_t x, uint32_t y, TileStatus *status);

  // Already cached (pixels or a missing/corrupt status)? No decode, no LRU touch.
  bool contains(uint32_t z, uint32_t x, uint32_t y) const;
  // Mark a cached tile as just used (keeps the current view's tiles from
  // being evicted by a prefetch). False if it is not cached.
  bool touch(uint32_t z, uint32_t x, uint32_t y);
  // Prefetch one tile: decode into the least recently used slot unless abort
  // gets set meanwhile (then nothing is cached and the old slot content is
  // gone, which is harmless: it was the oldest). Returns the status
  // (TileStatus::Aborted when abandoned). Not counted in decodes/decodeMs.
  TileStatus prefetch(TpkReader &pack, uint32_t z, uint32_t x, uint32_t y, const volatile bool *abort);
  // Optional millisecond clock for decodeMs (the device sets millis).
  void setClock(uint32_t (*ms)()) { clock_ = ms; }
  // Tiles decoded by get() and the time spent, since the caller last zeroed them.
  uint32_t decodes = 0, decodeMs = 0, prefetched = 0;

  int entries() const { return n_; }
  uint32_t hits = 0, misses = 0;

 private:
  struct Slot {
    uint32_t z, x, y;
    uint32_t lastUse;
    TileStatus status;
    bool used;
  };
  int n_ = 0;
  uint8_t *slab_ = nullptr;
  Slot *slots_ = nullptr;
  uint32_t tick_ = 0;
  SlabFree free_ = nullptr;
  uint32_t (*clock_)() = nullptr;
  int victimSlot();
};

}  // namespace ts
