#pragma once
// Reads and writes the user's aircraft through X-Plane datarefs.
#include <XPLMDataAccess.h>
#include <XPLMUtilities.h>

#include <array>

#include "core/engine.h"

namespace upset {

class Sim {
 public:
  Sim();
  // Names of required datarefs this X-Plane does not have.
  const std::string& missing() const { return missing_; }

  // False while paused or in replay, when the engine must not run.
  bool flying() const;
  AircraftState read() const;
  void apply(const Output& out);

 private:
  XPLMDataRef find(const char* name);
  void setMoments(Vec3 nm);

  // One of the "add your moment here" datarefs, shared with other plugins.
  struct Moment {
    XPLMDataRef ref;
    float added = 0;    // our share of the value we last wrote
    float written = 0;  // the whole value we last wrote
  };

  std::string missing_;
  XPLMDataRef paused_, replay_, altitude_, agl_, ias_, g_, onGround_, q_, p_, qRate_, r_, vx_, vy_,
      vz_, windX_, windY_, windZ_, mass_, jPitch_, jYaw_, jRoll_;
  std::array<Moment, 3> moments_;
  XPLMCommandRef autopilotOff_;
};

}  // namespace upset
