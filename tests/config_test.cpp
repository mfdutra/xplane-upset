#include "core/config.h"

#include <catch2/catch_test_macros.hpp>
#include <fstream>

using namespace upset;

TEST_CASE("sanitized clamps values and orders ranges") {
  Config c;
  c.pitchMinDeg = 500;
  c.pitchMaxDeg = -20;
  c.floorAglFt = 0;
  c = sanitized(c);
  CHECK(c.pitchMinDeg == -20);
  CHECK(c.pitchMaxDeg == 60);
  CHECK(c.floorAglFt == 1000);
}

TEST_CASE("config survives a save and load, and bad files give defaults") {
  const auto file = std::filesystem::temp_directory_path() / "xplane-upset-config-test.json";
  Config c;
  c.method = Method::Jump;
  c.triggerAltitudeFt = 12345;
  REQUIRE(saveConfig(file, c));
  CHECK(nlohmann::json(loadConfig(file)) == nlohmann::json(c));

  std::ofstream(file) << "{ not json";
  CHECK(nlohmann::json(loadConfig(file)) == nlohmann::json(Config{}));
  std::filesystem::remove(file);
  CHECK(nlohmann::json(loadConfig(file)) == nlohmann::json(Config{}));
}

TEST_CASE("the g meter's lower limit is never negative") {
  const auto lowLimit = [](double v) {
    Config c;
    c.gMeterMin = v;
    return sanitized(c).gMeterMin;
  };
  CHECK(Config{}.gMeterMin == 0.5);
  CHECK(lowLimit(-0.5) == 0.5);  // saved by 0.1.0-beta.1
  CHECK(lowLimit(0) == 0);
  CHECK(lowLimit(0.3) == 0.3);
  CHECK(lowLimit(2) == 0.5);
}
