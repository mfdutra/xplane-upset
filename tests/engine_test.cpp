#include "core/engine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

using namespace upset;
using Catch::Approx;

namespace {

constexpr double kDt = 1.0 / 30;

AircraftState cruise() {
  AircraftState s;
  s.altitudeFt = s.aglFt = 10000;
  s.iasKt = 120;
  s.velocityMs = {60, 0, 0};
  s.massKg = 1100;
  s.inertiaPerKg = {1.5, 2.0, 3.0};
  return s;
}

Config fixedUpset(double pitch, double bank, BankDirection dir = BankDirection::Right) {
  Config c;
  c.pitchMinDeg = c.pitchMaxDeg = pitch;
  c.bankMinDeg = c.bankMaxDeg = bank;
  c.bankDirection = dir;
  c.timerTrigger = false;
  return c;
}

// Rigid body with aerodynamic rate damping and a nose that resists pitching.
void fly(AircraftState& s, const Output& out, double dt) {
  if (out.pose) {
    s.attitude = out.pose->attitude;
    s.velocityMs = out.pose->velocityMs;
    s.ratesRad = {};
  }
  const Vec3 m = out.momentsNm.value_or(Vec3{});
  const Euler e = toEuler(s.attitude);
  const Vec3 accel{m.x / (s.massKg * s.inertiaPerKg.x) - 2.0 * s.ratesRad.x,
                   m.y / (s.massKg * s.inertiaPerKg.y) - 2.0 * s.ratesRad.y - 1.5 * e.pitch,
                   m.z / (s.massKg * s.inertiaPerKg.z) - 1.0 * s.ratesRad.z};
  s.ratesRad = s.ratesRad + accel * dt;
  const Vec3 w = s.ratesRad * (dt / 2);
  s.attitude = normalized(s.attitude * Quat{1, w.x, w.y, w.z});
}

// Steps until the push ends; returns false if it never does.
bool runPush(Engine& e, AircraftState& s, double dt = kDt) {
  for (double t = 0; t < 30; t += dt) {
    fly(s, e.step(s, dt), dt);
    if (e.phase() == Phase::Recovering) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("quaternions round-trip and match X-Plane's formula") {
  const Euler e{40 * kDeg, -20 * kDeg, 110 * kDeg};
  const Euler r = toEuler(toQuat(e));
  CHECK(r.bank == Approx(e.bank));
  CHECK(r.pitch == Approx(e.pitch));
  CHECK(r.heading == Approx(e.heading));

  const double p = e.heading / 2, t = e.pitch / 2, f = e.bank / 2;
  const Quat q = toQuat(e);
  CHECK(q.w == Approx(cos(p) * cos(t) * cos(f) + sin(p) * sin(t) * sin(f)));
  CHECK(q.x == Approx(cos(p) * cos(t) * sin(f) - sin(p) * sin(t) * cos(f)));
  CHECK(q.y == Approx(cos(p) * sin(t) * cos(f) + sin(p) * cos(t) * sin(f)));
  CHECK(q.z == Approx(-cos(p) * sin(t) * sin(f) + sin(p) * cos(t) * cos(f)));
}

TEST_CASE("push reaches the target attitude for light and heavy aircraft") {
  const auto [pitch, bank] = GENERATE(table<double, double>(
      {{20, 60}, {-20, 45}, {30, 0}, {0, 120}, {-10, 150}}));
  const double scale = GENERATE(1.0, 200.0);
  const double fps = GENERATE(20.0, 60.0);
  const auto dir = GENERATE(BankDirection::Left, BankDirection::Right);
  CAPTURE(pitch, bank, scale, fps);

  Engine e(1);
  e.setConfig(fixedUpset(pitch, bank, dir));
  AircraftState s = cruise();
  s.massKg *= scale;
  s.inertiaPerKg = s.inertiaPerKg * std::sqrt(scale);
  e.triggerNow();
  REQUIRE(runPush(e, s, 1 / fps));
  const Euler a = toEuler(s.attitude);
  CHECK(a.pitch / kDeg == Approx(pitch).margin(4));
  CHECK(std::abs(a.bank) / kDeg == Approx(bank).margin(4));
  if (bank > 10) CHECK((a.bank < 0) == (dir == BankDirection::Left));
}

TEST_CASE("push slows down to respect the g limits of a fast aircraft") {
  const auto [from, to] = GENERATE(table<double, double>({{20, -15}, {0, 40}}));
  Engine e(1);
  e.setConfig(fixedUpset(to, 60));
  AircraftState s = cruise();
  s.attitude = toQuat({0, from * kDeg, 0});
  e.triggerNow();
  double t = 0;
  for (; e.phase() != Phase::Recovering && t < 60; t += kDt) {
    fly(s, e.step(s, kDt), kDt);
    s.g = 1 + s.ratesRad.y * 190 / 9.81;  // at 190 m/s
  }
  CHECK(e.config().onsetSec < t);
  CHECK(toEuler(s.attitude).pitch / kDeg == Approx(to).margin(4));
  CHECK(toEuler(s.attitude).bank / kDeg == Approx(60).margin(4));
}

TEST_CASE("jump sets attitude and keeps airspeed and angle of attack") {
  Engine e(1);
  Config c = fixedUpset(25, 60, BankDirection::Left);
  c.method = Method::Jump;
  e.setConfig(c);
  AircraftState s = cruise();
  s.attitude = toQuat({0, 4 * kDeg, 200 * kDeg});
  s.windMs = {10, -5, 0};
  const auto airflow = [](const AircraftState& a) {
    return rotate(conjugate(a.attitude), a.velocityMs - a.windMs);
  };
  const Vec3 before = airflow(s);
  e.triggerNow();
  const Output out = e.step(s, kDt);
  REQUIRE(out.pose);
  CHECK(out.disconnectAutopilot);
  fly(s, out, 0);
  CHECK(toEuler(s.attitude).pitch / kDeg == Approx(25));
  CHECK(toEuler(s.attitude).bank / kDeg == Approx(-60));
  CHECK(length(airflow(s) - before) == Approx(0).margin(1e-9));
}

TEST_CASE("safety limits") {
  Engine e(1);
  e.setConfig(fixedUpset(20, 45));
  AircraftState s = cruise();

  SECTION("nothing starts below the floor") {
    s.aglFt = 4000;
    e.triggerNow();
    e.step(s, kDt);
    CHECK(e.phase() == Phase::Idle);
    CHECK_FALSE(e.message().empty());
  }
  SECTION("excess g releases the push") {
    e.triggerNow();
    e.step(s, kDt);
    REQUIRE(e.step(s, kDt).momentsNm);
    s.g = 3.5;
    CHECK_FALSE(e.step(s, kDt).momentsNm);
    CHECK(e.phase() == Phase::Recovering);
  }
  SECTION("stop releases immediately and disarms") {
    e.arm(true);
    e.triggerNow();
    e.step(s, kDt);
    e.stop("Stopped");
    CHECK_FALSE(e.step(s, kDt).momentsNm);
    CHECK_FALSE(e.armed());
  }
}

TEST_CASE("altitude trigger") {
  Engine e(1);
  Config c = fixedUpset(20, 45);
  c.altitudeTrigger = true;
  c.triggerAltitudeFt = 10000;
  c.crossing = Crossing::Climbing;
  e.setConfig(c);
  AircraftState s = cruise();
  const auto at = [&](double ft) {
    s.altitudeFt = ft;
    e.step(s, kDt);
    return e.phase();
  };

  SECTION("ignored while disarmed") {
    at(9990);
    CHECK(at(10010) == Phase::Idle);
  }
  SECTION("only in the chosen direction") {
    e.arm(true);
    at(10010);
    CHECK(at(9990) == Phase::Idle);
    CHECK(at(10005) == Phase::Upsetting);
  }
  SECTION("relocating the aircraft is not a crossing") {
    e.arm(true);
    at(5000);
    CHECK(at(20000) == Phase::Idle);
  }
}

TEST_CASE("timer fires, waits for recovery, then restarts") {
  Engine e(1);
  Config c = fixedUpset(20, 45);
  c.timerTrigger = true;
  c.timerMinSec = c.timerMaxSec = 10;
  e.setConfig(c);
  e.arm(true);
  AircraftState s = cruise();
  const auto secondsUntil = [&](Phase p) {
    double t = 0;
    for (; e.phase() != p && t < 60; t += kDt) fly(s, e.step(s, kDt), kDt);
    return t;
  };
  CHECK(secondsUntil(Phase::Upsetting) == Approx(10).margin(0.1));
  secondsUntil(Phase::Recovering);
  for (double t = 0; t < 30; t += kDt) e.step(s, kDt);  // still upset: no new one
  CHECK(e.phase() == Phase::Recovering);
  CHECK(e.history().empty());

  s.attitude = {};
  s.ratesRad = {};
  CHECK(secondsUntil(Phase::Idle) == Approx(3).margin(0.1));
  REQUIRE(e.history().size() == 1);
  CHECK(e.history().front().recovered);
  CHECK(e.history().front().recoverySec == Approx(30).margin(0.2));
  CHECK(secondsUntil(Phase::Upsetting) == Approx(10).margin(0.1));
}
