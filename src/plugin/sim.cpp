#include "plugin/sim.h"

namespace upset {
namespace {

constexpr double kFtPerM = 3.280839895;

// X-Plane's local axes are x east, y up, z south.
Vec3 toNed(double x, double y, double z) { return {-z, x, -y}; }

}  // namespace

XPLMDataRef Sim::find(const char* name) {
  const XPLMDataRef ref = XPLMFindDataRef(name);
  if (!ref) missing_ += std::string(missing_.empty() ? "" : ", ") + name;
  return ref;
}

Sim::Sim()
    : paused_(find("sim/time/paused")),
      replay_(find("sim/time/is_in_replay")),
      altitude_(find("sim/cockpit2/gauges/indicators/altitude_ft_pilot")),
      agl_(find("sim/flightmodel/position/y_agl")),
      ias_(find("sim/flightmodel/position/indicated_airspeed")),
      g_(find("sim/flightmodel2/misc/gforce_normal")),
      onGround_(find("sim/flightmodel/failures/onground_any")),
      q_(find("sim/flightmodel/position/q")),
      p_(find("sim/flightmodel/position/Prad")),
      qRate_(find("sim/flightmodel/position/Qrad")),
      r_(find("sim/flightmodel/position/Rrad")),
      vx_(find("sim/flightmodel/position/local_vx")),
      vy_(find("sim/flightmodel/position/local_vy")),
      vz_(find("sim/flightmodel/position/local_vz")),
      windX_(find("sim/weather/aircraft/wind_now_x_msc")),
      windY_(find("sim/weather/aircraft/wind_now_y_msc")),
      windZ_(find("sim/weather/aircraft/wind_now_z_msc")),
      mass_(find("sim/flightmodel/weight/m_total")),
      jPitch_(find("sim/aircraft/weight/acf_Jxx_unitmass")),
      jYaw_(find("sim/aircraft/weight/acf_Jyy_unitmass")),
      jRoll_(find("sim/aircraft/weight/acf_Jzz_unitmass")),
      moments_{Moment{find("sim/flightmodel/forces/L_plug_acf")},
               Moment{find("sim/flightmodel/forces/M_plug_acf")},
               Moment{find("sim/flightmodel/forces/N_plug_acf")}},
      autopilotOff_(XPLMFindCommand("sim/autopilot/servos_off_any")) {}

bool Sim::flying() const { return !XPLMGetDatai(paused_) && !XPLMGetDatai(replay_); }

AircraftState Sim::read() const {
  float q[4] = {1, 0, 0, 0};
  XPLMGetDatavf(q_, q, 0, 4);
  AircraftState s;
  s.altitudeFt = XPLMGetDataf(altitude_);
  s.aglFt = XPLMGetDataf(agl_) * kFtPerM;
  s.iasKt = XPLMGetDataf(ias_);
  s.g = XPLMGetDataf(g_);
  s.onGround = XPLMGetDatai(onGround_) != 0;
  s.attitude = normalized({q[0], q[1], q[2], q[3]});
  s.ratesRad = {XPLMGetDataf(p_), XPLMGetDataf(qRate_), XPLMGetDataf(r_)};
  s.velocityMs = toNed(XPLMGetDataf(vx_), XPLMGetDataf(vy_), XPLMGetDataf(vz_));
  s.windMs = toNed(XPLMGetDataf(windX_), XPLMGetDataf(windY_), XPLMGetDataf(windZ_));
  s.massKg = XPLMGetDataf(mass_);
  s.inertiaPerKg = {XPLMGetDataf(jRoll_), XPLMGetDataf(jPitch_), XPLMGetDataf(jYaw_)};
  return s;
}

void Sim::setMoments(Vec3 nm) {
  const auto set = [](Moment& m, double value) {
    if (value == 0 && m.added == 0) return;
    // X-Plane clears these every frame. Should a value ever survive, take our
    // old share out again, so that it cannot build up.
    const float now = XPLMGetDataf(m.ref);
    const float others = now == m.written ? now - m.added : now;
    m.added = static_cast<float>(value);
    m.written = others + m.added;
    XPLMSetDataf(m.ref, m.written);
  };
  set(moments_[0], nm.x);
  set(moments_[1], nm.y);
  set(moments_[2], nm.z);
}

void Sim::apply(const Output& out) {
  if (out.disconnectAutopilot && autopilotOff_) XPLMCommandOnce(autopilotOff_);
  if (out.pose) {
    const Quat& a = out.pose->attitude;
    float q[4] = {static_cast<float>(a.w), static_cast<float>(a.x), static_cast<float>(a.y),
                  static_cast<float>(a.z)};
    XPLMSetDatavf(q_, q, 0, 4);
    const Vec3& v = out.pose->velocityMs;
    XPLMSetDataf(vx_, static_cast<float>(v.y));
    XPLMSetDataf(vy_, static_cast<float>(-v.z));
    XPLMSetDataf(vz_, static_cast<float>(-v.x));
    XPLMSetDataf(p_, 0);
    XPLMSetDataf(qRate_, 0);
    XPLMSetDataf(r_, 0);
  }
  setMoments(out.momentsNm.value_or(Vec3{}));
}

}  // namespace upset
