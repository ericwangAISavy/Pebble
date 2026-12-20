#pragma once
// Immediate-mode motion. Views ask, every frame, for the value a property should show given its
// target; Motion remembers where each property is and moves it there on a critically damped spring
// (gentle start, gentle stop, never overshoots). Properties not asked for in a frame are forgotten.
// The app renders frames only while Animating() is true, so an idle Pebble costs nothing.
// With reduced motion (Windows "Animation effects" off) every value snaps and nothing loops.
#include <any>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace pebble {

using MotionKey = uint64_t;

constexpr MotionKey MKey(const char* tag, int64_t id = 0) {
  uint64_t h = 1469598103934665603ull;  // FNV-1a
  for (const char* p = tag; *p; ++p) h = (h ^ static_cast<unsigned char>(*p)) * 1099511628211ull;
  return (h ^ static_cast<uint64_t>(id)) * 1099511628211ull;
}

// Settle times (ms) used across the app, so motion feels like one system.
namespace motion {
constexpr float Size = 220;     // surface morphs
constexpr float Layout = 240;   // rows sliding into new places
constexpr float Fade = 160;     // things appearing or leaving
constexpr float Hover = 120;    // hover and press feedback
constexpr float Scroll = 200;
constexpr float Swap = 260;     // text fade-through (duration)
constexpr float Dock = 320;     // sliding to a screen edge after a drag
}  // namespace motion

inline float SmoothStep(float t) {
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return t * t * (3 - 2 * t);
}
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
// Fade-through: what leaves is gone by just past halfway; what arrives starts a little before.
// The two barely overlap, so text never doubles up at this size.
inline float FadeOutPart(float t) { return 1.f - SmoothStep(t / 0.55f); }
inline float FadeInPart(float t) { return SmoothStep((t - 0.3f) / 0.7f); }

template <class T>
struct SwapView {
  const T* cur = nullptr;
  const T* prev = nullptr;  // null when there is nothing to fade out
  float t = 1;              // 0 = just changed, 1 = settled (linear; use FadeOutPart/FadeInPart)
  float out() const { return prev ? FadeOutPart(t) : 0.f; }
  float in() const { return prev ? FadeInPart(t) : 1.f; }
};

class Motion {
 public:
  void SetReduced(bool reduced) { reduced_ = reduced; }
  // While set (the first frame of a new scene), properties seen for the first time start settled:
  // whatever is on screen when a scene appears arrives with the scene's crossfade, not one by one.
  void SetFresh(bool fresh) { fresh_ = fresh; }
  bool Fresh() const { return fresh_; }
  bool Reduced() const { return reduced_; }

  // Starts a frame at the given time. dt is capped so a frame after a long idle never jumps.
  void BeginFrame(double nowMs);
  // Drops properties nobody asked for this frame.
  void EndFrame();
  double Now() const { return now_; }
  // True while any property is still moving or a view asked to keep frames coming.
  bool Animating() const { return moving_ || keepAlive_ || slowAlive_; }
  // Only slow ambient motion (a breathing glow) is running: a lower frame rate is enough.
  bool OnlySlow() const { return slowAlive_ && !moving_ && !keepAlive_; }
  // A view showing something that moves on its own (a spinner) asks for the next frame.
  void KeepAlive() {
    if (!reduced_) keepAlive_ = true;
  }
  // Like KeepAlive, for slow motion that looks the same at ~30 frames a second.
  void KeepAliveSlow() {
    if (!reduced_) slowAlive_ = true;
  }

  // The value to show for key, moving toward target. A key seen for the first time starts at
  // `initial` (NaN = at the target, no animation).
  float Spring(MotionKey key, float target, float settleMs, float initial = NAN);
  // 0..1 visibility that fades in when on turns true (from 0 the first time) and out when false.
  float Fade(MotionKey key, bool on, float settleMs = motion::Fade, float initial = 0.f) {
    return Spring(key, on ? 1.f : 0.f, settleMs, initial);
  }
  // Jumps a property straight to a value (for example after a drag).
  void Set(MotionKey key, float value);
  bool Has(MotionKey key) const { return values_.count(key) != 0; }
  // The current value of a property (kept alive this frame), or fallback when there is none.
  float Get(MotionKey key, float fallback) {
    auto it = values_.find(key);
    if (it == values_.end()) return fallback;
    it->second.frame = frame_;
    return it->second.x;
  }

  // Crossfade between the previous and current value of a piece of content.
  template <class T>
  SwapView<T> Swap(MotionKey key, const T& value, float durationMs = motion::Swap);

  // Time-based helpers for looping motion (only call while KeepAlive is wanted).
  float Phase(float periodMs) const { return reduced_ ? 0.f : static_cast<float>(std::fmod(now_, periodMs) / periodMs); }

  size_t Count() const { return values_.size() + swaps_.size(); }  // for tests
  // For tests: how many springs are still moving.
  int MovingCount() const {
    int n = 0;
    for (auto& [k, v] : values_) n += v.x != v.target;
    return n;
  }

 private:
  struct Value {
    float x = 0, v = 0, target = 0;
    uint32_t frame = 0;
  };
  struct SwapEntry {
    std::any cur, prev;
    double start = -1e9;
    float duration = 0;
    uint32_t frame = 0;
  };
  std::unordered_map<MotionKey, Value> values_;
  std::unordered_map<MotionKey, SwapEntry> swaps_;
  double now_ = 0, last_ = -1;
  float dt_ = 0;
  uint32_t frame_ = 0;
  bool reduced_ = false, moving_ = false, keepAlive_ = false, slowAlive_ = false, fresh_ = false;
};

template <class T>
SwapView<T> Motion::Swap(MotionKey key, const T& value, float durationMs) {
  SwapEntry& e = swaps_[key];
  e.frame = frame_;
  if (!e.cur.has_value()) {
    e.cur = value;
  } else if (!(*std::any_cast<T>(&e.cur) == value)) {
    if (reduced_) {
      e.prev.reset();
    } else {
      // Changing again mid-fade: the newest replaces what was arriving; what is leaving stays.
      const bool midFade = now_ - e.start < e.duration && e.prev.has_value();
      if (!midFade) e.prev = std::move(e.cur);
      e.start = now_;
      e.duration = durationMs;
    }
    e.cur = value;
  }
  SwapView<T> out;
  out.cur = std::any_cast<T>(&e.cur);
  const float raw = e.duration > 0 ? static_cast<float>((now_ - e.start) / e.duration) : 1.f;
  if (raw >= 1.f || !e.prev.has_value()) {
    e.prev.reset();
    out.t = 1;
  } else {
    out.prev = std::any_cast<T>(&e.prev);
    out.t = raw < 0 ? 0 : raw;
    moving_ = true;
  }
  return out;
}

}  // namespace pebble
