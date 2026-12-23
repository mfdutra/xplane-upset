#pragma once
// What the recovery g meter shows: zones and scale. Drawing is in plugin/g_meter.
#include <algorithm>
#include <cmath>

namespace upset {

struct GBand {
  double min = -0.5, max = 2.5;
};

enum class GZone { Safe, NearLow, NearHigh, TooLow, TooHigh };

inline GZone gZone(double g, GBand band) {
  constexpr double kNear = 0.3;  // warn this close to a limit
  if (g > band.max) return GZone::TooHigh;
  if (g < band.min) return GZone::TooLow;
  if (g > band.max - kNear) return GZone::NearHigh;
  if (g < band.min + kNear) return GZone::NearLow;
  return GZone::Safe;
}

// Dial range in whole g, with room for a visible no-go zone at both ends.
inline GBand gScale(GBand band) {
  return {std::floor(band.min - 1.5), std::ceil(band.max + 1.5)};
}

// Position on the dial in degrees, counterclockwise from 3 o'clock. The scale
// runs clockwise over 240 degrees, with the gap at the bottom.
inline double gAngleDeg(double g, GBand scale) {
  const double t = (std::clamp(g, scale.min, scale.max) - scale.min) / (scale.max - scale.min);
  return 210 - 240 * t;
}

}  // namespace upset
