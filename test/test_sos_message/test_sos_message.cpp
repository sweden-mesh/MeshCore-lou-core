#include <gtest/gtest.h>
#include <cmath>
#include "helpers/SosMessage.h"

static std::string alarm(bool has, double lat, double lon, int pct) {
  char out[SOS_TEXT_MAX];
  sosText(has, lat, lon, pct, out, sizeof(out));
  return out;
}

TEST(SosText, IsFieldMeshsTextToTheLetter) {
  EXPECT_EQ("!SOS 48.7758,9.1829 bat78%", alarm(true, 48.7758, 9.1829, 78));
  EXPECT_EQ("!SOS no GPS bat78%", alarm(false, 0, 0, 78));
}

TEST(SosText, FourDecimalsSouthAndWestToo) {
  EXPECT_EQ("!SOS -33.9000,-70.6123 bat5%", alarm(true, -33.9, -70.61234, 5));
}

TEST(SosText, APositionThatIsNoneIsNeverWritten) {
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, 0.0, 0.0, 50)) << "0, 0 is MeshCore's no position";
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, 91.0, 10.0, 50));
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, 10.0, 181.0, 50));
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, std::nan(""), 10.0, 50));
}

TEST(SosText, TheLongestFitsItsBuffer) {
  char out[SOS_TEXT_MAX];
  int n = sosText(true, -89.99999, -179.99999, 100, out, sizeof(out));
  EXPECT_LT(n, SOS_TEXT_MAX);
  EXPECT_EQ((int)strlen(out), n);
}

TEST(SosText, TheAllClearIsNoAlarmToAFieldMeshRadio) {
  char out[SOS_TEXT_MAX];
  sosAllClearText(64, out, sizeof(out));
  EXPECT_STREQ("!ALLCLEAR bat64%", out);
  EXPECT_EQ(nullptr, strstr(out, "!SOS")) << "FieldMesh sounds its alarm on any text with !SOS in it";
}

TEST(SosBattery, PercentBetweenEmptyAndFull) {
  EXPECT_EQ(0, sosBatteryPercent(3000, 3000, 4200));
  EXPECT_EQ(100, sosBatteryPercent(4200, 3000, 4200));
  EXPECT_EQ(50, sosBatteryPercent(3600, 3000, 4200));
  EXPECT_EQ(0, sosBatteryPercent(2500, 3000, 4200));
  EXPECT_EQ(100, sosBatteryPercent(5000, 3000, 4200));
  EXPECT_EQ(0, sosBatteryPercent(3600, 4200, 4200)) << "a board with no range";
}

TEST(SosPosition, AnAppHandsOverLatitudeCommaLongitude) {
  double lat = 0, lon = 0;
  ASSERT_TRUE(sosParsePosition("57.1234,14.5678", &lat, &lon));
  EXPECT_DOUBLE_EQ(57.1234, lat);
  EXPECT_DOUBLE_EQ(14.5678, lon);
  ASSERT_TRUE(sosParsePosition("-33.9,-70.6", &lat, &lon));
  EXPECT_DOUBLE_EQ(-33.9, lat);
  EXPECT_DOUBLE_EQ(-70.6, lon);
}

TEST(SosPosition, AnythingElseIsNoPosition) {
  double lat = 1, lon = 2;
  for (const char* bad : { "", "57.1", "57.1,", ",14.5", "57.1,14.5,3", "57.1 14.5", "north,east", "0,0",
                           "91,10", "10,181", "57.1,14.5x", "123456789012345678901,1" }) {
    EXPECT_FALSE(sosParsePosition(bad, &lat, &lon)) << "'" << bad << "'";
  }
  EXPECT_EQ(1, lat) << "a refused text changes nothing";
  EXPECT_EQ(2, lon);
}

TEST(SosLimiter, TheFirstAlarmGoesAtOnce) {
  SosLimiter limiter;
  EXPECT_EQ(0u, limiter.waitSeconds(0));
  EXPECT_EQ(0u, limiter.waitSeconds(123456));
}

TEST(SosLimiter, ASecondWithinTheMinuteWaits) {
  SosLimiter limiter;
  limiter.sent(1000);
  EXPECT_EQ(60u, limiter.waitSeconds(1000));
  EXPECT_EQ(60u, limiter.waitSeconds(1001)) << "rounded up: never 0 while it must wait";
  EXPECT_EQ(1u, limiter.waitSeconds(60999));
  EXPECT_EQ(0u, limiter.waitSeconds(61000));
  EXPECT_EQ(0u, limiter.waitSeconds(500000));
}

TEST(SosLimiter, AnAlarmSentAtTheClocksZeroStillCounts) {
  SosLimiter limiter;
  limiter.sent(0);
  EXPECT_EQ(60u, limiter.waitSeconds(0));
}

TEST(SosLimiter, TheMinuteIsRightAcrossTheClocksWrap) {
  SosLimiter limiter;
  limiter.sent(0xFFFFFF00u);
  EXPECT_GT(limiter.waitSeconds(0x00000100u), 0u);
  EXPECT_EQ(0u, limiter.waitSeconds(0xFFFFFF00u + 60000u));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

// An alarm heard (L22-C10b).
TEST(SosHeard, OnlyOnTheSosChannel) {
  EXPECT_TRUE(sosHeardAlarm("#sos", "Kent: !SOS 57.7800,14.1600 bat80%"));
  EXPECT_TRUE(sosHeardAlarm("#SOS", "Kent: !SOS no GPS bat80%"));
  EXPECT_FALSE(sosHeardAlarm("#sosa", "Kent: !SOS no GPS bat80%"));
  EXPECT_FALSE(sosHeardAlarm("#so", "Kent: !SOS no GPS bat80%"));
  EXPECT_FALSE(sosHeardAlarm("Public", "Kent: !SOS no GPS bat80%"));
  EXPECT_FALSE(sosHeardAlarm("#sos", "Kent: hello"));
}

TEST(SosHeard, TheAllClearIsNotAnAlarm) {
  char text[SOS_TEXT_MAX];
  sosAllClearText(50, text, sizeof(text));
  EXPECT_FALSE(sosHeardAlarm("#sos", text));
  EXPECT_TRUE(sosHeardAllClear("#sos", text));
  EXPECT_FALSE(sosHeardAllClear("Public", text));
  EXPECT_FALSE(sosHeardAllClear("#sos", "!SOS no GPS !ALLCLEAR"));   // an alarm wins
}

TEST(SosHeard, SoundsAtOnceThenEveryRepeatUntilStopped) {
  SosHeard a;
  EXPECT_FALSE(a.due(1000));
  a.start(1000);
  EXPECT_TRUE(a.active());
  EXPECT_TRUE(a.due(1000));
  EXPECT_FALSE(a.due(1000 + SOS_HEARD_REPEAT_MILLIS - 1));
  EXPECT_TRUE(a.due(1000 + SOS_HEARD_REPEAT_MILLIS));
  a.stop();
  EXPECT_FALSE(a.active());
  EXPECT_FALSE(a.due(1000 + 10 * SOS_HEARD_REPEAT_MILLIS));
}

TEST(SosHeard, RepeatsAcrossTheMillisWrap) {
  SosHeard a;
  a.start(0xFFFFF000UL);
  EXPECT_TRUE(a.due(0xFFFFF000UL));
  EXPECT_FALSE(a.due(0xFFFFFFFFUL));
  EXPECT_TRUE(a.due(0xFFFFF000UL + SOS_HEARD_REPEAT_MILLIS));
}

// The position is the GPS's own fix, and only a fresh one (lou-25).
TEST(SosFixPosition, AFixUpToTheAgeAskedForAndNoOlder) {
  double lat = 0, lon = 0;
  EXPECT_TRUE(sosFixPosition(true, 57781234, -14160001, 60000, 60000, &lat, &lon));
  EXPECT_NEAR(57.781234, lat, 1e-9);
  EXPECT_NEAR(-14.160001, lon, 1e-9);
  EXPECT_TRUE(sosFixPosition(true, 1000000, 1000000, 0, 0, &lat, &lon));
}

TEST(SosFixPosition, NoFixAnOldOneOrAnImpossibleOneLeavesThePositionAlone) {
  double lat = 7, lon = 8;
  EXPECT_FALSE(sosFixPosition(false, 57781234, 14160001, 0, 60000, &lat, &lon));
  EXPECT_FALSE(sosFixPosition(true, 57781234, 14160001, 60001, 60000, &lat, &lon));
  EXPECT_FALSE(sosFixPosition(true, 0, 0, 0, 60000, &lat, &lon));
  EXPECT_FALSE(sosFixPosition(true, 91000000, 14160001, 0, 60000, &lat, &lon));
  EXPECT_EQ(7, lat);
  EXPECT_EQ(8, lon);
}

TEST(SosFixPosition, AFixFromBeforeTheAlarmIsNotTheFollowUps) {
  SosFixWait w;
  w.start(0xFFFFFF00UL, true);
  double lat, lon;
  uint32_t now = 0x00000100UL;   // 512 ms later, across the wrap
  EXPECT_EQ(512u, w.waited(now));
  EXPECT_FALSE(sosFixPosition(true, 57781234, 14160001, 513, w.waited(now), &lat, &lon));
  EXPECT_TRUE(sosFixPosition(true, 57781234, 14160001, 512, w.waited(now), &lat, &lon));
}

// A second alarm when a fix arrives (L22-C10c).
TEST(SosFixWait, SendsOnceWhenAFixComesInTime) {
  SosFixWait w;
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(1000, true)) << "nothing armed, nothing sent";
  w.start(1000, true);
  EXPECT_TRUE(w.waiting());
  EXPECT_TRUE(w.gpsWasOff());
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(2000, false));
  EXPECT_EQ(SOS_FIX_SEND, w.check(1000 + SOS_FIX_WAIT_MILLIS - 1, true));
  w.stop();   // it went out
  EXPECT_FALSE(w.waiting());
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(1000 + SOS_FIX_WAIT_MILLIS - 1, true)) << "one more, not two";
}

TEST(SosFixWait, GivesUpAfterTenMinutesWithoutAFix) {
  SosFixWait w;
  w.start(1000, false);
  EXPECT_FALSE(w.gpsWasOff());
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(999 + SOS_FIX_WAIT_MILLIS, false));
  EXPECT_EQ(SOS_FIX_GIVE_UP, w.check(1000 + SOS_FIX_WAIT_MILLIS, false));
  w.stop();
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(1000 + SOS_FIX_WAIT_MILLIS + 1, true));
}

TEST(SosFixWait, AnAlarmThatCouldNotBeSentIsTriedAgainUntilTheWaitIsOver) {
  SosFixWait w;
  w.start(1000, true);
  EXPECT_EQ(SOS_FIX_SEND, w.check(5000, true));
  w.notSent(5000);
  EXPECT_TRUE(w.waiting()) << "the alarm is not lost";
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(5000 + SOS_FIX_RETRY_MILLIS - 1, true)) << "not in every loop";
  EXPECT_EQ(SOS_FIX_SEND, w.check(5000 + SOS_FIX_RETRY_MILLIS, true));
  w.notSent(5000 + SOS_FIX_RETRY_MILLIS);
  EXPECT_EQ(SOS_FIX_GIVE_UP, w.check(1000 + SOS_FIX_WAIT_MILLIS + SOS_FIX_LATE_MILLIS, true));
  w.start(700000, true);
  w.notSent(700000);
  w.start(700001, true);
  EXPECT_EQ(SOS_FIX_SEND, w.check(700002, true)) << "a new alarm does not wait for the last one's try";
}

TEST(SosFixWait, TheTryAgainIsRightAcrossTheMillisWrap) {
  SosFixWait w;
  w.start(0xFFFFF000UL, true);
  w.notSent(0xFFFFFF00UL);
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(0x00000100UL, true));
  EXPECT_EQ(SOS_FIX_SEND, w.check(0xFFFFFF00UL + SOS_FIX_RETRY_MILLIS, true));
}

// The GPS search a new alarm finds under way must not begin again from nothing.
TEST(SosFixWait, ANewAlarmDuringTheWaitRestartsTheTenMinutesAndNotTheGps) {
  SosFixWait w;
  EXPECT_TRUE(w.start(1000, true)) << "off: switched on";
  EXPECT_FALSE(w.start(301000, false)) << "on already, by the first alarm";
  EXPECT_TRUE(w.gpsWasOff()) << "still to go off at the end";
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(1000 + SOS_FIX_WAIT_MILLIS, false)) << "the first alarm's ten minutes";
  EXPECT_EQ(SOS_FIX_GIVE_UP, w.check(301000 + SOS_FIX_WAIT_MILLIS, false));
  w.stop();
  EXPECT_TRUE(w.start(2000000, true)) << "a new wait switches it on again";
}

TEST(SosFixWait, AGpsTheOwnerHasOnIsNeverSwitched) {
  SosFixWait w;
  EXPECT_FALSE(w.start(1000, false));
  EXPECT_FALSE(w.start(2000, false));
  EXPECT_FALSE(w.gpsWasOff());
  EXPECT_TRUE(w.start(3000, true)) << "the owner switched it off during the wait";
  w.stop();
  w.start(5000, false);
  EXPECT_FALSE(w.gpsWasOff()) << "an earlier wait says nothing about this one";
}

TEST(SosFixWait, WakesAGpsThatSleepsBetweenItsLooks) {
  SosFixWait w;
  EXPECT_FALSE(w.wakesGps(1800, false)) << "no alarm";
  w.start(1000, false);
  EXPECT_FALSE(w.wakesGps(1800, true)) << "looking now: left to finish";
  EXPECT_FALSE(w.wakesGps(0, false)) << "runs all the time, so it is off or not there";
  EXPECT_FALSE(w.gpsWoken());
  EXPECT_TRUE(w.wakesGps(1800, false));
  EXPECT_TRUE(w.gpsWoken()) << "the owner's period is put back at the end";
  EXPECT_FALSE(w.wakesGps(SOS_FIX_GPS_PERIOD_SECS, false)) << "woken already";
  w.start(5000, false);
  EXPECT_TRUE(w.gpsWoken()) << "a new alarm does not forget it";
  w.stop();
  EXPECT_FALSE(w.wakesGps(1800, false));
  w.start(9000, false);
  EXPECT_FALSE(w.gpsWoken()) << "a new wait, nothing woken yet";
}

// A GPS that is asleep when its period is set to 0 stays asleep, so the alarm would wait in vain.
TEST(SosFixWait, ThePeriodThatWakesTheGpsIsNeverNought) {
  EXPECT_GT(SOS_FIX_GPS_PERIOD_SECS, 0);
}

TEST(SosFixWait, AGpsSwitchedOffDuringTheWaitGoesOnAgainAndOffAtTheEnd) {
  SosFixWait w;
  EXPECT_FALSE(w.needsGps(1000, false)) << "no alarm";
  w.start(1000, false);
  EXPECT_FALSE(w.needsGps(1000 + SOS_FIX_SWITCH_MILLIS, true)) << "it is on";
  EXPECT_FALSE(w.needsGps(1000 + SOS_FIX_SWITCH_MILLIS - 1, false)) << "it may just be starting";
  EXPECT_FALSE(w.gpsWasOff());
  EXPECT_TRUE(w.needsGps(1000 + SOS_FIX_SWITCH_MILLIS, false));
  EXPECT_TRUE(w.gpsWasOff());
  EXPECT_FALSE(w.needsGps(1001 + SOS_FIX_SWITCH_MILLIS, false)) << "one that will not start is not switched each time round";
  EXPECT_TRUE(w.needsGps(1000 + 2 * SOS_FIX_SWITCH_MILLIS, false));
  w.stop();
  EXPECT_FALSE(w.needsGps(1000 + 9 * SOS_FIX_SWITCH_MILLIS, false));
}

TEST(SosFixWait, AFixInHandAtTheEndIsStillSentForAMinute) {
  SosFixWait w;
  w.start(0xFFFFFF00u, false);
  const uint32_t end = 0xFFFFFF00u + SOS_FIX_WAIT_MILLIS;
  w.notSent(end - 500);
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(end, true)) << "waits for the next try, does not give up";
  EXPECT_EQ(SOS_FIX_SEND, w.check(end + 500, true));
  EXPECT_EQ(SOS_FIX_SEND, w.check(end + SOS_FIX_LATE_MILLIS - 1, true));
  EXPECT_EQ(SOS_FIX_GIVE_UP, w.check(end + SOS_FIX_LATE_MILLIS, true));
  EXPECT_EQ(SOS_FIX_GIVE_UP, w.check(end, false)) << "without one it ends on time";
}

TEST(SosFixWait, StoppedByAnAllClear) {
  SosFixWait w;
  w.start(1000, true);
  w.stop();
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(2000, true));
}

TEST(SosFixWait, WaitsAcrossTheMillisWrap) {
  SosFixWait w;
  w.start(0xFFFFF000UL, true);
  EXPECT_EQ(SOS_FIX_NOTHING, w.check(0x00001000UL, false));
  EXPECT_EQ(SOS_FIX_SEND, w.check(0x00002000UL, true));
}
