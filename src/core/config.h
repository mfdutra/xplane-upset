#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>

namespace upset {

enum class Method { Push, Jump };
enum class BankDirection { Random, Left, Right };
enum class Crossing { Either, Climbing, Descending };

// Everything the instructor can set. Each upset picks random values within the
// min/max ranges; equal values make it repeatable.
struct Config {
  Method method = Method::Push;
  double onsetSec = 3;  // push only: time to reach the target; longer if g limits require it

  bool pitchEnabled = true;
  double pitchMinDeg = 15;  // positive is nose up
  double pitchMaxDeg = 25;

  bool bankEnabled = true;
  double bankMinDeg = 45;
  double bankMaxDeg = 60;
  BankDirection bankDirection = BankDirection::Random;

  bool disconnectAutopilot = true;

  bool altitudeTrigger = false;
  double triggerAltitudeFt = 10000;
  Crossing crossing = Crossing::Either;

  bool timerTrigger = true;
  double timerMinSec = 60;
  double timerMaxSec = 180;

  double floorAglFt = 5000;  // no upset starts below this height
  double maxG = 3.0;         // a push is released outside these limits
  double minG = -0.5;

  bool gMeter = true;       // show the g meter while recovering
  double gMeterMin = 0.5;   // the band the pilot should stay in; never negative
  double gMeterMax = 2.5;
};

NLOHMANN_JSON_SERIALIZE_ENUM(Method, {{Method::Push, "push"}, {Method::Jump, "jump"}})
NLOHMANN_JSON_SERIALIZE_ENUM(BankDirection, {{BankDirection::Random, "random"},
                                             {BankDirection::Left, "left"},
                                             {BankDirection::Right, "right"}})
NLOHMANN_JSON_SERIALIZE_ENUM(Crossing, {{Crossing::Either, "either"},
                                        {Crossing::Climbing, "climbing"},
                                        {Crossing::Descending, "descending"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    Config, method, onsetSec, pitchEnabled, pitchMinDeg, pitchMaxDeg, bankEnabled, bankMinDeg,
    bankMaxDeg, bankDirection, disconnectAutopilot, altitudeTrigger, triggerAltitudeFt, crossing,
    timerTrigger, timerMinSec, timerMaxSec, floorAglFt, maxG, minG, gMeter,
    gMeterMin, gMeterMax)

// Clamps every value to a supported range and orders each min/max pair.
Config sanitized(Config c);

// Returns the defaults if the file is missing or unreadable.
Config loadConfig(const std::filesystem::path& file);
bool saveConfig(const std::filesystem::path& file, const Config& c);

}  // namespace upset
