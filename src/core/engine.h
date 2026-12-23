#pragma once
// Decides when an upset happens and what is done to the aircraft. Knows
// nothing about X-Plane: feed it the aircraft state once per frame and apply
// the Output it returns.
#include <deque>
#include <optional>
#include <random>
#include <string>

#include "core/config.h"
#include "core/math.h"

namespace upset {

struct AircraftState {
  double altitudeFt = 0;  // indicated
  double aglFt = 0;
  double iasKt = 0;
  double g = 1;
  bool onGround = false;
  Quat attitude;
  Vec3 ratesRad;        // body rates: roll, pitch, yaw
  Vec3 velocityMs;      // NED, over the ground
  Vec3 windMs;          // NED, direction the air moves towards
  double massKg = 1;
  Vec3 inertiaPerKg{1, 1, 1};  // m^2: roll, pitch, yaw
};

struct Pose {
  Quat attitude;
  Vec3 velocityMs;
};

struct Output {
  std::optional<Vec3> momentsNm;  // extra body moments for this frame
  std::optional<Pose> pose;       // set the aircraft to this, at zero body rates
  bool disconnectAutopilot = false;
};

enum class Phase { Idle, Upsetting, Recovering };
NLOHMANN_JSON_SERIALIZE_ENUM(Phase, {{Phase::Idle, "idle"},
                                     {Phase::Upsetting, "upsetting"},
                                     {Phase::Recovering, "recovering"}})

struct UpsetRecord {
  std::string trigger;
  double pitchDeg = 0, bankDeg = 0;  // target; bank is positive to the right
  bool recovered = false;
  double recoverySec = 0;  // from the end of the push or jump to stable flight
  double altitudeLostFt = 0;
  double maxG = 1, minG = 1, maxIasKt = 0;
  std::string note;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(UpsetRecord, trigger, pitchDeg, bankDeg, recovered, recoverySec,
                                   altitudeLostFt, maxG, minG, maxIasKt, note)

class Engine {
 public:
  explicit Engine(unsigned seed) : rng_(seed) {}

  void setConfig(const Config& c);
  const Config& config() const { return config_; }

  void arm(bool on);
  bool armed() const { return armed_; }

  // Starts an upset on the next step, armed or not. Safety limits still apply.
  void triggerNow() { manual_ = true; }
  // Stops pushing the aircraft and disarms.
  void stop(const std::string& why);
  // The flight was reset or another aircraft was loaded.
  void reset();

  Output step(const AircraftState& s, double dt);

  Phase phase() const { return phase_; }
  const std::string& message() const { return message_; }
  const std::deque<UpsetRecord>& history() const { return history_; }  // newest first

 private:
  std::optional<std::string> dueTrigger(const AircraftState& s, double dt);
  std::optional<std::string> blockedReason(const AircraftState& s) const;
  Output begin(const AircraftState& s, const std::string& trigger);
  Output push(const AircraftState& s, double dt);
  void recordExtremes(const AircraftState& s);
  void release(const std::string& note);
  void trackRecovery(const AircraftState& s, double dt);
  void finish(bool recovered, const std::string& note);
  void scheduleTimer();
  double random(double lo, double hi);

  std::mt19937 rng_;
  Config config_;
  bool armed_ = false;
  bool manual_ = false;
  Phase phase_ = Phase::Idle;
  std::string message_;
  std::deque<UpsetRecord> history_;

  double timerLeft_ = 0;
  std::optional<double> lastAltitudeFt_;

  // The upset in progress
  UpsetRecord current_;
  double onset_ = 0;
  Euler from_, to_;
  double elapsed_ = 0;
  double settling_ = 0;
  double progress_ = 0;  // push only, 0..1: how far the target has moved
  Vec3 integral_;
  double startAltitudeFt_ = 0, lowestAltitudeFt_ = 0;
  double stableFor_ = 0;
};

}  // namespace upset
