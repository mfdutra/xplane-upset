#include "core/config.h"

#include <algorithm>
#include <fstream>

namespace upset {

Config sanitized(Config c) {
  const auto range = [](double& lo, double& hi, double min, double max) {
    const auto [a, b] = std::minmax({std::clamp(lo, min, max), std::clamp(hi, min, max)});
    lo = a;
    hi = b;
  };
  c.onsetSec = std::clamp(c.onsetSec, 1.0, 15.0);
  range(c.pitchMinDeg, c.pitchMaxDeg, -60, 60);
  range(c.bankMinDeg, c.bankMaxDeg, 0, 150);
  c.triggerAltitudeFt = std::clamp(c.triggerAltitudeFt, 1000.0, 60000.0);
  range(c.timerMinSec, c.timerMaxSec, 10, 3600);
  c.floorAglFt = std::clamp(c.floorAglFt, 1000.0, 40000.0);
  c.maxG = std::clamp(c.maxG, 1.5, 8.0);
  c.minG = std::clamp(c.minG, -4.0, 0.5);
  c.gMeterMin = std::clamp(c.gMeterMin, -3.0, 0.5);
  c.gMeterMax = std::clamp(c.gMeterMax, 1.5, 8.0);
  return c;
}

Config loadConfig(const std::filesystem::path& file) try {
  std::ifstream in(file);
  return in ? sanitized(nlohmann::json::parse(in).get<Config>()) : Config{};
} catch (const nlohmann::json::exception&) {
  return {};
}

bool saveConfig(const std::filesystem::path& file, const Config& c) {
  std::ofstream out(file);
  out << nlohmann::json(c).dump(2) << '\n';
  return out.good();
}

}  // namespace upset
