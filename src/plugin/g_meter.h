#pragma once
// Large g meter in the center of the screen, shown while the pilot recovers.
// Clicks pass through it.
#include <XPLMDisplay.h>
#include <XPLMPanelGraphics.h>

#include <string>

#include "core/g_gauge.h"

namespace upset {

class GMeter {
 public:
  explicit GMeter(const std::string& fontFile);
  ~GMeter();
  GMeter(const GMeter&) = delete;
  GMeter& operator=(const GMeter&) = delete;

  // Call every frame.
  void update(bool visible, double g, GBand band, double dt);

 private:
  void show();
  void draw() const;

  XPLMFontHandle font_;
  XPLMWindowID window_ = nullptr;
  bool visible_ = false;
  double g_ = 1;  // lightly smoothed, so that the digits can be read
  GBand band_;
};

}  // namespace upset
