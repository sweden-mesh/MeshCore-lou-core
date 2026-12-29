#include <gtest/gtest.h>
#include <helpers/OwnPlace.h>
#include "helpers/PositionRounding.h"

// Invented places, none of them anybody's.
static const double LAT = 57.123456, LON = 14.654321;

static double metresApart(double lat1, double lon1, double lat2, double lon2) {
  double dy = (lat1 - lat2) * POS_METRES_PER_DEGREE;
  double dx = (lon1 - lon2) * POS_METRES_PER_DEGREE * cos(lat1 * 0.017453292519943295);
  return sqrt(dx * dx + dy * dy);
}

TEST(OwnPlace, AfterAnotherFirmwareItIsTheOwnersOnlyIfItHasNotMoved) {
  EXPECT_EQ(1, ownPlaceStill(1, LAT, LON, LAT, LON));
  EXPECT_EQ(0, ownPlaceStill(1, LAT + 0.000001, LON, LAT, LON));
  EXPECT_EQ(0, ownPlaceStill(1, LAT, LON + 0.000001, LAT, LON));
  EXPECT_EQ(0, ownPlaceStill(0, LAT, LON, LAT, LON)) << "never the owner's";
}

TEST(PositionRounding, OffLeavesThePositionAsItIs) {
  double lat = LAT, lon = LON;
  roundPosition(POS_ROUND_OFF, &lat, &lon);
  EXPECT_EQ(LAT, lat);
  EXPECT_EQ(LON, lon);
}

TEST(PositionRounding, OnlyTheThreeSizes) {
  EXPECT_TRUE(positionRoundingOk(0));
  EXPECT_TRUE(positionRoundingOk(100));
  EXPECT_TRUE(positionRoundingOk(500));
  EXPECT_TRUE(positionRoundingOk(1000));
  EXPECT_FALSE(positionRoundingOk(1));
  EXPECT_FALSE(positionRoundingOk(250));
  EXPECT_FALSE(positionRoundingOk(65536 + 100));
  double lat = LAT, lon = LON;
  roundPosition(250, &lat, &lon);
  EXPECT_EQ(LAT, lat) << "a size that is none of them changes nothing";
}

TEST(PositionRounding, ThePositionMovesAndNeverFartherThanHalfTheSquaresDiagonal) {
  for (uint16_t metres : { 100, 500, 1000 }) {
    double lat = LAT, lon = LON;
    roundPosition(metres, &lat, &lon);
    double moved = metresApart(LAT, LON, lat, lon);
    EXPECT_GT(moved, 0.0) << metres;
    EXPECT_LE(moved, metres * 0.7072) << metres;
  }
}

TEST(PositionRounding, EveryPositionInOneSquareGetsTheSameCentre) {
  double lat1 = LAT, lon1 = LON;
  roundPosition(500, &lat1, &lon1);
  // 30 m away in each direction from the centre is inside the same 500 m square
  double lat2 = lat1 + 30.0 / POS_METRES_PER_DEGREE, lon2 = lon1 - 30.0 / POS_METRES_PER_DEGREE;
  roundPosition(500, &lat2, &lon2);
  EXPECT_DOUBLE_EQ(lat1, lat2);
  EXPECT_DOUBLE_EQ(lon1, lon2);
}

TEST(PositionRounding, ItIsTheCentreOfTheSquareNotACorner) {
  double step = 1000.0 / POS_METRES_PER_DEGREE;
  double row = floor(57.1 / step);
  double lat = row * step + 0.0000001, lon = LON;   // just inside the square's southern edge
  roundPosition(1000, &lat, &lon);
  EXPECT_NEAR((row + 0.5) * step, lat, 1e-9);
}

TEST(PositionRounding, RoundingARoundedPositionChangesNothing) {
  double lat = LAT, lon = LON;
  roundPosition(1000, &lat, &lon);
  double lat2 = lat, lon2 = lon;
  roundPosition(1000, &lat2, &lon2);
  EXPECT_DOUBLE_EQ(lat, lat2);
  EXPECT_DOUBLE_EQ(lon, lon2);
}

TEST(PositionRounding, TheNextSquareHasAnotherCentreOneSquareAway) {
  double lat1 = LAT, lon1 = LON;
  roundPosition(100, &lat1, &lon1);
  double lat2 = lat1 + 100.0 / POS_METRES_PER_DEGREE, lon2 = lon1;
  roundPosition(100, &lat2, &lon2);
  EXPECT_NEAR(100.0, (lat2 - lat1) * POS_METRES_PER_DEGREE, 0.001);
  // the columns of that row are a little narrower, so its centre may sit up to half a square aside
  EXPECT_LE(metresApart(lat1, lon1, lat2, lon2), 112.0);
}

TEST(PositionRounding, TheSquareIsAsWideAsItIsHighAlsoFarNorth) {
  // at 68 degrees north a degree of longitude is 0.37 of one at the equator
  double lat1 = 68.4, lon1 = 20.2;
  roundPosition(1000, &lat1, &lon1);
  double lat2 = lat1, lon2 = lon1 + 1000.0 / (POS_METRES_PER_DEGREE * cos(lat1 * 0.017453292519943295));
  roundPosition(1000, &lat2, &lon2);
  EXPECT_NEAR(1000.0, metresApart(lat1, lon1, lat2, lon2), 5.0);
}

TEST(PositionRounding, SouthAndWestOfZeroWorkTheSame) {
  double lat = -33.9, lon = -70.6;
  roundPosition(500, &lat, &lon);
  double moved = metresApart(-33.9, -70.6, lat, lon);
  EXPECT_GT(moved, 0.0);
  EXPECT_LE(moved, 500 * 0.7072);
}

TEST(PositionRounding, NoPositionStaysNoPosition) {
  double lat = 0.0, lon = 0.0;
  roundPosition(1000, &lat, &lon);
  EXPECT_EQ(0.0, lat) << "0, 0 is how MeshCore says it has no position";
  EXPECT_EQ(0.0, lon);
}

TEST(PositionRounding, AtThePoleNothingIsDividedByZero) {
  double lat = 89.9999, lon = 10.0;
  roundPosition(1000, &lat, &lon);
  EXPECT_TRUE(std::isfinite(lat));
  EXPECT_TRUE(std::isfinite(lon));
}

TEST(TelemetryPosition, AChosenContactGetsItExactAndEveryoneGetsItRounded) {
  EXPECT_TRUE(telemetryPositionRounded(500, true));
  EXPECT_FALSE(telemetryPositionRounded(500, false));
  EXPECT_FALSE(telemetryPositionRounded(POS_ROUND_OFF, true));
}

TEST(PositionCos, WithinAFewTenthsOfAPerCentOfCosAtEveryWholeDegree) {
  for (int d = -89; d <= 89; d++) {
    const double want = cos(d * 0.017453292519943295);
    EXPECT_NEAR(want, positionCosLatitude(d), 0.0040) << d << " degrees";
  }
  EXPECT_DOUBLE_EQ(1.0, positionCosLatitude(0));
  EXPECT_DOUBLE_EQ(0.0, positionCosLatitude(90));
  EXPECT_DOUBLE_EQ(0.0, positionCosLatitude(-95)) << "beyond the pole: no width, the caller's floor holds";
}

// The place the owner saved (helpers/OwnPlace.h, L25-6). All places are invented.
// What the companion does with CMD_SET_ADVERT_LATLON, step by step.
struct Saved {
  uint8_t own = 0;
  double lat = 57.5, lon = 14.5;
  int32_t told_lat = 0, told_lon = 0;
  void set(long la, long lo, bool gps_on, double now_lat, double now_lon) {
    if (!placeIsEcho(la, lo, gps_on, now_lat, now_lon, told_lat, told_lon)) ownPlaceSet(la, lo, &own, &lat, &lon, &told_lat, &told_lon);
    placeToSave(own, now_lat, now_lon, &lat, &lon);   // savePrefs()
  }
};

TEST(OwnPlace, OneTheOwnerSetsIsTheirsAndIsSaved) {
  for (bool gps_on : {false, true}) {
    Saved s;
    s.set(-33500000, -70600000, gps_on, 58.5, 15.5);
    EXPECT_EQ(1, s.own);
    EXPECT_DOUBLE_EQ(-33.5, s.lat);
    EXPECT_DOUBLE_EQ(-70.6, s.lon);
  }
  Saved s;
  s.set(0, 14000000, false, 0, 0);
  EXPECT_EQ(1, s.own) << "the equator is a place";
  s.set(57000000, 0, false, 0, 0);
  EXPECT_EQ(1, s.own) << "so is Greenwich";
}

TEST(OwnPlace, TheOwnerCanGoBackToThePlaceTheRadioFirstTold) {
  Saved s;
  s.told_lat = 57500000; s.told_lon = 14500000;
  s.set(58000000, 15000000, true, 59.3, 18.1);
  s.set(57500000, 14500000, true, 59.3, 18.1);
  EXPECT_EQ(57.5, s.lat);
  EXPECT_EQ(14.5, s.lon);
  s.set(58000000, 14500000, true, 59.3, 18.1);   // only north, and back
  s.set(57500000, 14500000, true, 59.3, 18.1);
  EXPECT_EQ(57.5, s.lat);
  s.set(57500000, 15000000, true, 59.3, 18.1);   // only east, and back
  s.set(57500000, 14500000, true, 59.3, 18.1);
  EXPECT_EQ(14.5, s.lon);
  s.set(0, 0, true, 59.3, 18.1);
  s.set(57500000, 14500000, true, 59.3, 18.1);
  EXPECT_EQ(1, s.own) << "taken away and set again";
  EXPECT_EQ(57.5, s.lat);
}

TEST(OwnPlace, NoughtTakesItAwayAlsoWhenTheRadioToldNought) {
  for (bool gps_on : {false, true}) {
    Saved s;
    s.own = 1;
    s.set(0, 0, gps_on, 0, 0);
    EXPECT_EQ(0, s.own);
  }
}

TEST(OwnPlace, TheGpssPlaceSentBackNeverReplacesTheOwners) {
  Saved s;
  s.own = 1;   // home, 57.5 14.5; the GPS is on, on a trip
  s.told_lat = 59300000; s.told_lon = 18100000;
  s.set(59300000, 18100000, true, 59.3, 18.1);
  EXPECT_EQ(1, s.own);
  EXPECT_EQ(57.5, s.lat);
  EXPECT_EQ(14.5, s.lon);
  s.set(59300000, 18100000, true, 59.301, 18.102);   // the radio has moved since the page was opened
  EXPECT_EQ(57.5, s.lat);
}

TEST(OwnPlace, TheGpssPlaceSentBackIsNotTheOwnersChoice) {
  Saved s;
  s.told_lat = 59300000; s.told_lon = 18100000;
  s.set(59300000, 18100000, true, 59.301, 18.102);
  EXPECT_EQ(0, s.own);
  EXPECT_EQ(59.301, s.lat) << "none of their own: the last one known, as in MeshCore";
  s.set(59301000, 18102000, true, 59.301, 18.102);
  EXPECT_EQ(0, s.own) << "read by another way than the app's start";
  s.set(59300000, 18100000, false, 59.3, 18.1);
  EXPECT_EQ(1, s.own) << "GPS off: the owner agrees to it";
}

TEST(OwnPlace, AnotherPlaceIsNoEcho) {
  const long la = 57123456, lo = 14654321;
  EXPECT_TRUE(placeIsEcho(la, lo, true, 57.1234567, 14.6543209, 0, 0)) << "cut to millionths";
  for (long d : {-3L, 3L}) {
    EXPECT_FALSE(placeIsEcho(la + d, lo, true, 57.123456, 14.654321, la, lo));
    EXPECT_FALSE(placeIsEcho(la, lo + d, true, 57.123456, 14.654321, la, lo));
  }
}

TEST(OwnPlace, ItStaysWhenSettingsAreSavedOnATrip) {
  double lat = 57.5, lon = 14.5;
  placeToSave(true, 59.3, 18.1, &lat, &lon);
  EXPECT_EQ(57.5, lat);
  EXPECT_EQ(14.5, lon);
  placeToSave(false, 59.3, 18.1, &lat, &lon);
  EXPECT_EQ(59.3, lat) << "none set: the last one known, as in MeshCore";
  EXPECT_EQ(18.1, lon);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
