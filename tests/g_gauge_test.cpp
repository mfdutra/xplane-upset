#include "core/g_gauge.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace upset;
using Catch::Approx;

TEST_CASE("g zones for the default band") {
  const GBand band;
  CHECK(gZone(1.0, band) == GZone::Safe);
  CHECK(gZone(2.4, band) == GZone::NearHigh);
  CHECK(gZone(2.5, band) == GZone::NearHigh);
  CHECK(gZone(2.51, band) == GZone::TooHigh);
  CHECK(gZone(-0.4, band) == GZone::NearLow);
  CHECK(gZone(-0.51, band) == GZone::TooLow);
}

TEST_CASE("g scale leaves room beyond the band and clamps the pointer") {
  const GBand scale = gScale({});
  CHECK(scale.min == -2);
  CHECK(scale.max == 4);
  CHECK(gAngleDeg(-2, scale) == Approx(210));
  CHECK(gAngleDeg(1, scale) == Approx(90));
  CHECK(gAngleDeg(9, scale) == Approx(-30));
}
