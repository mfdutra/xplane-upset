#include "core/engine.h"

#include <cmath>
#include <utility>

namespace upset {
namespace {

constexpr std::size_t kHistorySize = 20;
constexpr double kStableSec = 3;         // stable this long counts as recovered
constexpr double kSettleSec = 3;         // extra time once the target stops moving
constexpr double kMaxPushSec = 40;       // gives up after this long
constexpr double kGBand = 1.0;           // the push slows down this close to a g limit
constexpr double kReachedRad = 3 * kDeg;
constexpr double kMissedRad = 5 * kDeg;
constexpr double kMaxAltitudeStepFt = 500;  // larger jumps are relocations

// Attitude controller, in angular acceleration, so that one tuning fits every
// aircraft. Three equal poles at kPole rad/s.
constexpr double kPole = 2.5;
constexpr double kP = 3 * kPole * kPole;
constexpr double kD = 3 * kPole;
constexpr double kI = kPole * kPole * kPole;
constexpr Vec3 kMaxAccel{3.0, 2.0, 0.6};  // rad/s^2: roll, pitch, yaw

Vec3 clampEach(Vec3 v, Vec3 limit) {
  return {std::clamp(v.x, -limit.x, limit.x), std::clamp(v.y, -limit.y, limit.y),
          std::clamp(v.z, -limit.z, limit.z)};
}

// Smooth 0..1 ramp that starts and ends at zero rate.
double ease(double t) { return t * t * (3 - 2 * t); }
double easeRate(double t) { return 6 * t * (1 - t); }

bool isStable(const AircraftState& s) {
  const Euler e = toEuler(s.attitude);
  const double path = std::atan2(-s.velocityMs.z, std::hypot(s.velocityMs.x, s.velocityMs.y));
  return std::abs(e.bank) < 10 * kDeg && std::abs(e.pitch) < 15 * kDeg && std::abs(path) < 8 * kDeg;
}

}  // namespace

double Engine::random(double lo, double hi) {
  return lo < hi ? std::uniform_real_distribution<>(lo, hi)(rng_) : lo;
}

void Engine::scheduleTimer() { timerLeft_ = random(config_.timerMinSec, config_.timerMaxSec); }

void Engine::setConfig(const Config& c) {
  const Config next = sanitized(c);
  const bool reschedule = next.timerTrigger != config_.timerTrigger ||
                          next.timerMinSec != config_.timerMinSec ||
                          next.timerMaxSec != config_.timerMaxSec;
  config_ = next;
  if (reschedule) scheduleTimer();
}

void Engine::arm(bool on) {
  if (on && !armed_) {
    scheduleTimer();
    lastAltitudeFt_.reset();
  }
  armed_ = on;
  message_.clear();
}

void Engine::stop(const std::string& why) {
  if (phase_ != Phase::Idle) finish(false, why);
  arm(false);
  manual_ = false;
  message_ = why;
}

void Engine::reset() {
  const bool wasActive = armed_ || phase_ != Phase::Idle;
  stop(wasActive ? "Disarmed: flight was reset" : "");
  lastAltitudeFt_.reset();
}

std::optional<std::string> Engine::blockedReason(const AircraftState& s) const {
  if (!config_.pitchEnabled && !config_.bankEnabled) return "Pitch and bank are both turned off";
  if (s.onGround) return "Aircraft is on the ground";
  if (s.aglFt < config_.floorAglFt) return "Below the minimum height";
  return std::nullopt;
}

std::optional<std::string> Engine::dueTrigger(const AircraftState& s, double dt) {
  const auto last = std::exchange(lastAltitudeFt_, s.altitudeFt);
  if (std::exchange(manual_, false)) return "manual";
  if (!armed_) return std::nullopt;

  if (config_.altitudeTrigger && last && std::abs(s.altitudeFt - *last) < kMaxAltitudeStepFt) {
    const double at = config_.triggerAltitudeFt;
    const bool climbed = *last < at && s.altitudeFt >= at;
    const bool descended = *last > at && s.altitudeFt <= at;
    if ((climbed && config_.crossing != Crossing::Descending) ||
        (descended && config_.crossing != Crossing::Climbing))
      return "altitude";
  }
  if (config_.timerTrigger) {
    timerLeft_ -= dt;
    // While blocked the timer stays due, so the upset comes once it is safe.
    if (timerLeft_ <= 0) return "timer";
  }
  return std::nullopt;
}

Output Engine::step(const AircraftState& s, double dt) {
  const auto trigger = dueTrigger(s, phase_ == Phase::Idle ? dt : 0);
  switch (phase_) {
    case Phase::Idle:
      if (!trigger) return {};
      if (const auto reason = blockedReason(s)) {
        message_ = "Upset held back: " + *reason;
        return {};
      }
      return begin(s, *trigger);
    case Phase::Upsetting:
      return push(s, dt);
    case Phase::Recovering:
      trackRecovery(s, dt);
      return {};
  }
  return {};
}

Output Engine::begin(const AircraftState& s, const std::string& trigger) {
  message_.clear();
  onset_ = config_.onsetSec;
  elapsed_ = progress_ = settling_ = stableFor_ = 0;
  integral_ = {};
  startAltitudeFt_ = lowestAltitudeFt_ = s.altitudeFt;

  from_ = to_ = toEuler(s.attitude);
  if (config_.pitchEnabled) to_.pitch = random(config_.pitchMinDeg, config_.pitchMaxDeg) * kDeg;
  if (config_.bankEnabled) {
    const bool left = config_.bankDirection == BankDirection::Left ||
                      (config_.bankDirection == BankDirection::Random && random(0, 1) < 0.5);
    to_.bank = random(config_.bankMinDeg, config_.bankMaxDeg) * kDeg * (left ? -1 : 1);
  }
  current_ = {.trigger = trigger,
              .pitchDeg = to_.pitch / kDeg,
              .bankDeg = to_.bank / kDeg,
              .maxG = s.g,
              .minG = s.g,
              .maxIasKt = s.iasKt};

  Output out{.disconnectAutopilot = config_.disconnectAutopilot};
  if (config_.method == Method::Jump) {
    // Turn the airflow with the aircraft. Angle of attack is unchanged, so the
    // jump itself causes neither a stall nor a g spike.
    const Quat q = toQuat(to_);
    const Vec3 air = rotate(conjugate(s.attitude), s.velocityMs - s.windMs);
    out.pose = Pose{q, rotate(q, air) + s.windMs};
    release("");
  } else {
    phase_ = Phase::Upsetting;
  }
  return out;
}

void Engine::recordExtremes(const AircraftState& s) {
  current_.maxG = std::max(current_.maxG, s.g);
  current_.minG = std::min(current_.minG, s.g);
  current_.maxIasKt = std::max(current_.maxIasKt, s.iasKt);
  lowestAltitudeFt_ = std::min(lowestAltitudeFt_, s.altitudeFt);
}

Output Engine::push(const AircraftState& s, double dt) {
  recordExtremes(s);
  elapsed_ += dt;

  if (s.g > config_.maxG || s.g < config_.minG) {
    release("Released early: g limit");
    return {};
  }
  if (s.onGround || s.aglFt < 0.8 * config_.floorAglFt) {
    release("Released early: too low");
    return {};
  }

  // Fast aircraft pull a lot of g for a given pitch rate. Near a g limit the
  // target moves more slowly, so the push takes longer instead of failing.
  const double margin = std::min(config_.maxG - s.g, s.g - config_.minG);
  const double pace = std::clamp(margin / kGBand, 0.0, 1.0) / onset_;
  progress_ = std::min(progress_ + pace * dt, 1.0);
  const double t = progress_;
  if (t >= 1) settling_ += dt;
  const Euler now = toEuler(s.attitude);
  const Euler ref{std::lerp(from_.bank, to_.bank, ease(t)),
                  std::lerp(from_.pitch, to_.pitch, ease(t)),
                  now.heading};  // heading is left free
  const Vec3 error = rotationVector(normalized(conjugate(s.attitude) * toQuat(ref)));

  const bool reached = length(error) < kReachedRad;
  if ((t >= 1 && (reached || settling_ > kSettleSec)) || elapsed_ > kMaxPushSec) {
    release(length(error) < kMissedRad ? "" : "Target attitude not fully reached");
    return {};
  }

  // Desired body rates, letting the aircraft turn at the rate it already has.
  const double bankRate = (to_.bank - from_.bank) * easeRate(t) * pace;
  const double pitchRate = (to_.pitch - from_.pitch) * easeRate(t) * pace;
  const double sb = std::sin(now.bank), cb = std::cos(now.bank);
  const double sp = std::sin(now.pitch), cp = std::max(std::cos(now.pitch), 0.2);
  const double turnRate = (s.ratesRad.y * sb + s.ratesRad.z * cb) / cp;
  const Vec3 rates{bankRate - turnRate * sp, pitchRate * cb + turnRate * cp * sb,
                   -pitchRate * sb + turnRate * cp * cb};

  integral_ = clampEach(integral_ + error * (kI * dt), kMaxAccel * 0.7);
  const Vec3 accel =
      clampEach(error * kP + (rates - s.ratesRad) * kD + integral_, kMaxAccel);
  return {.momentsNm = Vec3{accel.x * s.inertiaPerKg.x * s.massKg,
                            accel.y * s.inertiaPerKg.y * s.massKg,
                            accel.z * s.inertiaPerKg.z * s.massKg}};
}

void Engine::release(const std::string& note) {
  phase_ = Phase::Recovering;
  elapsed_ = stableFor_ = 0;
  current_.note = note;
}

void Engine::trackRecovery(const AircraftState& s, double dt) {
  recordExtremes(s);
  elapsed_ += dt;
  stableFor_ = isStable(s) ? stableFor_ + dt : 0;
  if (stableFor_ >= kStableSec) finish(true, current_.note);
}

void Engine::finish(bool recovered, const std::string& note) {
  current_.recovered = recovered;
  current_.recoverySec = std::max(0.0, elapsed_ - stableFor_);
  current_.altitudeLostFt = startAltitudeFt_ - lowestAltitudeFt_;
  current_.note = note;
  history_.push_front(current_);
  if (history_.size() > kHistorySize) history_.pop_back();
  phase_ = Phase::Idle;
  scheduleTimer();  // the next interval starts after the recovery
}

}  // namespace upset
