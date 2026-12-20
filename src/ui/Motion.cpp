#include "Motion.h"

#include <algorithm>

namespace pebble {

void Motion::BeginFrame(double nowMs) {
  now_ = nowMs;
  // After an idle gap the first frame counts as one normal frame, so motion starts gently.
  const double gap = last_ < 0 ? 0.0 : nowMs - last_;
  dt_ = static_cast<float>((gap > 50.0 ? 1000.0 / 60.0 : std::max(gap, 0.0)) / 1000.0);
  last_ = nowMs;
  ++frame_;
  moving_ = false;
  keepAlive_ = false;
  slowAlive_ = false;
}

void Motion::EndFrame() {
  for (auto it = values_.begin(); it != values_.end();)
    it = it->second.frame == frame_ ? std::next(it) : values_.erase(it);
  for (auto it = swaps_.begin(); it != swaps_.end();)
    it = it->second.frame == frame_ ? std::next(it) : swaps_.erase(it);
}

float Motion::Spring(MotionKey key, float target, float settleMs, float initial) {
  auto [it, fresh] = values_.try_emplace(key);
  Value& s = it->second;
  if (fresh) {
    s.x = std::isnan(initial) || fresh_ ? target : initial;
    s.v = 0;
  }
  s.target = target;
  s.frame = frame_;
  if (reduced_ || settleMs <= 0) {
    s.x = target;
    s.v = 0;
    return s.x;
  }
  // Critically damped spring, solved exactly for this step (stable at any dt).
  const float w = 5.8f / (settleMs / 1000.f);  // reaches ~98% by settleMs
  const float x0 = s.x - target;
  const float e = std::exp(-w * dt_);
  const float c = s.v + w * x0;
  s.x = target + (x0 + c * dt_) * e;
  s.v = (c - w * (x0 + c * dt_)) * e;
  const float span = std::max(1.f, std::abs(target));
  if (std::abs(s.x - target) < 0.002f * span && std::abs(s.v) < 0.02f * span) {
    s.x = target;
    s.v = 0;
  } else {
    moving_ = true;
  }
  return s.x;
}

void Motion::Set(MotionKey key, float value) {
  Value& s = values_[key];
  s.x = s.target = value;
  s.v = 0;
  s.frame = frame_;
}

}  // namespace pebble
