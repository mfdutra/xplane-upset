#include "plugin/g_meter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/math.h"

namespace upset {
namespace {

constexpr double kSmoothingSec = 0.08;
constexpr double kScreenShare = 0.5;  // of the smaller screen dimension

struct Center {
  float x, y;
  XPLMVertex_t at(double angleDeg, double radius) const {
    return {x + static_cast<float>(radius * std::cos(angleDeg * kDeg)),
            y + static_cast<float>(radius * std::sin(angleDeg * kDeg))};
  }
};

uint32_t color(float r, float g, float b, float a = 1) { return XPLMMakeColor(r, g, b, a); }

void arc(Center c, double from, double to, double inner, double outer, uint32_t fill) {
  const int steps = std::max(2, static_cast<int>(std::abs(to - from) / 3));
  std::vector<XPLMVertex_t> v;
  v.reserve(2 * (steps + 1));
  for (int i = 0; i <= steps; ++i) {
    const double angle = std::lerp(from, to, static_cast<double>(i) / steps);
    v.push_back(c.at(angle, inner));
    v.push_back(c.at(angle, outer));
  }
  XPLMQuadstrip(fill, v.data(), static_cast<int>(v.size()));
}

}  // namespace

GMeter::GMeter(const std::string& fontFile) : font_(XPLMCreateFont(xplm_CharSetASCII)) {
  XPLMFontAddFace(font_, fontFile.c_str());  // reports a failure in Log.txt
}

GMeter::~GMeter() {
  if (window_) XPLMDestroyWindow(window_);
  XPLMDestroyFont(font_);
}

void GMeter::update(bool visible, double g, GBand band, double dt) {
  band_ = band;
  g_ = visible && visible_ ? g_ + (g - g_) * (1 - std::exp(-dt / kSmoothingSec)) : g;
  if (visible == visible_) return;
  visible_ = visible;
  if (visible) show();
  else if (window_) XPLMSetWindowIsVisible(window_, 0);
}

void GMeter::show() {
  int left, top, right, bottom;
  XPLMGetScreenBoundsGlobal(&left, &top, &right, &bottom);
  const int size = std::max(280, static_cast<int>(std::min(right - left, top - bottom) * kScreenShare));
  const int x = (left + right - size) / 2, y = (top + bottom - size) / 2;
  if (!window_) {
    XPLMCreateWindow_t p{};
    p.structSize = sizeof(p);
    p.left = x;
    p.bottom = y;
    p.right = x + size;
    p.top = y + size;
    p.refcon = this;
    p.drawWindowFunc = [](XPLMWindowID, void* self) { static_cast<GMeter*>(self)->draw(); };
    p.decorateAsFloatingWindow = xplm_WindowDecorationNone;
    p.layer = xplm_WindowLayerFlightOverlay;
    p.contentType = xplm_WindowContentTypePanelGraphics;
    window_ = XPLMCreateWindowEx(&p);
    if (!window_) return;
  }
  // Sized again each time, because the screen may have changed. The main
  // monitor is used, so the meter is not split between two screens.
  XPLMSetWindowPositioningMode(window_, xplm_WindowPositionFree, -1);
  XPLMSetWindowGeometry(window_, x, y + size, x + size, y);
  XPLMSetWindowPositioningMode(window_, xplm_WindowCenterOnMonitor, -1);
  XPLMSetWindowIsVisible(window_, 1);
}

void GMeter::draw() const {
  int left, top, right, bottom;
  XPLMGetWindowGeometry(window_, &left, &top, &right, &bottom);
  const Center c{(left + right) / 2.0f, (top + bottom) / 2.0f};
  const double r = std::min(right - left, top - bottom) / 2.0;
  const auto text = [&](double size, double x, double y, uint32_t fill, const char* s) {
    XPLMFontDrawString(font_, fill, static_cast<float>(size), c.x + static_cast<float>(x),
                       c.y + static_cast<float>(y), s, xplm_JustCenter);
  };

  const uint32_t white = color(1, 1, 1), black = color(0, 0, 0, 0.85f);
  const uint32_t green = color(0.16f, 0.75f, 0.38f), red = color(0.92f, 0.12f, 0.12f);
  const uint32_t amber = color(1, 0.75f, 0.1f);

  const GZone zone = gZone(g_, band_);
  const bool out = zone == GZone::TooLow || zone == GZone::TooHigh;
  const bool nearLimit = zone == GZone::NearLow || zone == GZone::NearHigh;
  const GBand scale = gScale(band_);
  const double start = gAngleDeg(scale.min, scale), end = gAngleDeg(scale.max, scale);
  const double low = gAngleDeg(band_.min, scale), high = gAngleDeg(band_.max, scale);

  // Face: nearly clear, so the horizon shows through, and red outside the band.
  arc(c, 0, 360, 0, r, out ? color(0.85f, 0, 0, 0.45f) : color(0, 0, 0, 0.18f));
  if (out) arc(c, 0, 360, 0.965 * r, r, red);

  // Scale: a thin green band and thick red no-go zones.
  arc(c, start, end, 0.66 * r, 0.95 * r, color(0, 0, 0, 0.6f));
  arc(c, start, low, 0.80 * r, 0.94 * r, red);
  arc(c, high, end, 0.80 * r, 0.94 * r, red);
  arc(c, low, high, 0.87 * r, 0.94 * r, green);
  for (const double limit : {low, high}) {
    const std::array v{c.at(limit, 0.78 * r), c.at(limit, 0.95 * r)};
    XPLMLinesWithWidth(white, static_cast<float>(0.018 * r), v.data(), 2);
  }
  for (int g = static_cast<int>(scale.min); g <= static_cast<int>(scale.max); ++g) {
    const double angle = gAngleDeg(g, scale);
    const std::array v{c.at(angle, 0.86 * r), c.at(angle, 0.94 * r)};
    XPLMLinesWithWidth(white, static_cast<float>(0.010 * r), v.data(), 2);
    const XPLMVertex_t at = c.at(angle, 0.73 * r);
    text(0.10 * r, at.x - c.x, at.y - c.y - 0.036 * r, white, std::to_string(g).c_str());
  }

  // Pointer, black-edged to stand out on every background.
  const double angle = gAngleDeg(g_, scale);
  const auto pointer = [&](double tip, double base, double halfWidthDeg, uint32_t fill) {
    const std::array v{c.at(angle, tip * r), c.at(angle + halfWidthDeg, base * r),
                       c.at(angle - halfWidthDeg, base * r)};
    XPLMPolygon(fill, v.data(), static_cast<int>(v.size()));
  };
  pointer(0.97, 0.50, 7.5, black);
  pointer(0.93, 0.52, 5.5, nearLimit ? amber : white);

  // Readout
  char value[16];
  std::snprintf(value, sizeof value, "%+.1f", g_);
  const uint32_t digits = nearLimit ? amber : white;
  text(0.34 * r, 0.012 * r, -0.112 * r, black, value);
  text(0.34 * r, 0, -0.10 * r, digits, value);
  text(0.11 * r, 0, -0.25 * r, digits, "G");

  if (out || nearLimit) {
    const bool isHigh = zone == GZone::TooHigh || zone == GZone::NearHigh;
    const char* message = out ? (isHigh ? "TOO MUCH PULL" : "TOO MUCH PUSH")
                              : (isHigh ? "PULL LIMIT" : "PUSH LIMIT");
    const float w = static_cast<float>(0.62 * r), y0 = c.y - static_cast<float>(0.68 * r),
                y1 = c.y - static_cast<float>(0.46 * r);
    const std::array box{XPLMVertex_t{c.x - w, y0}, XPLMVertex_t{c.x + w, y0},
                         XPLMVertex_t{c.x + w, y1}, XPLMVertex_t{c.x - w, y1}};
    XPLMPolygon(out ? red : black, box.data(), static_cast<int>(box.size()));
    text(0.145 * r, 0, -0.62 * r, out ? white : amber, message);
  }
}

}  // namespace upset
