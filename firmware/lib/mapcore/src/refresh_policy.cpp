#include "refresh_policy.h"

namespace ts {

const char *displayModeName(DisplayMode m) { return m == DisplayMode::Fast ? "Fast B&W" : "Gray"; }

DisplayMode displayModeFromNvs(int stored, bool grayAvailable, bool defaultFast) {
  if (!grayAvailable) return DisplayMode::Fast;
  if (stored == (int)DisplayMode::Gray) return DisplayMode::Gray;
  if (stored == (int)DisplayMode::Fast) return DisplayMode::Fast;
  return defaultFast ? DisplayMode::Fast : DisplayMode::Gray;
}

RefreshKind RefreshPolicy::onChange(ChangeKind c, uint32_t now) {
  if (c == ChangeKind::None) return RefreshKind::None;
  lastChange_ = now;
  // Fast B&W: the first frame and page changes use the panel's stock full
  // refresh. The short "fast full" left the black weak over wide areas of
  // the glass (seen on the slate 2026-12-10); the stock one does not.
  if (first_) {
    first_ = false;
    if (mode_ == DisplayMode::Fast) return settle();
    return full();
  }
  if (mode_ == DisplayMode::Fast) {
    if (c == ChangeKind::Page) return settle();
    restDue_ = true;
    partials_++;
    return RefreshKind::FastPartial;
  }
  if (c == ChangeKind::Zoom || c == ChangeKind::Screen || c == ChangeKind::Page) return full();
  if (++partials_ > maxPartials_) return full();
  if (gray4_) dithered_ = true;
  return RefreshKind::Partial1;
}

RefreshKind RefreshPolicy::settle() {
  partials_ = 0;
  restDue_ = false;
  return RefreshKind::FastSettle;
}

RefreshKind RefreshPolicy::resting(ChangeKind c, uint32_t now) {
  if (mode_ != DisplayMode::Fast || c == ChangeKind::None) return onChange(c, now);
  lastChange_ = now;
  first_ = false;
  return settle();
}

RefreshKind RefreshPolicy::poll(uint32_t now) {
  if (mode_ == DisplayMode::Fast) {
    if (restDue_ && now - lastChange_ >= fastQuiet()) return settle();
    return RefreshKind::None;
  }
  if (gray4_ && dithered_ && settleMs_ > 0 && now - lastChange_ >= settleMs_) return full();
  return RefreshKind::None;
}

uint32_t RefreshPolicy::msUntilDue(uint32_t now) const {
  uint32_t wait;
  if (mode_ == DisplayMode::Fast) {
    if (!restDue_) return 0xFFFFFFFFu;
    wait = fastQuiet();
  } else {
    if (!(gray4_ && dithered_ && settleMs_ > 0)) return 0xFFFFFFFFu;
    wait = settleMs_;
  }
  uint32_t el = now - lastChange_;
  return el >= wait ? 0 : wait - el;
}

}  // namespace ts
