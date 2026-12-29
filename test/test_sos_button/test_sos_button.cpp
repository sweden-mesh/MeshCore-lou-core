#include <gtest/gtest.h>
#include <vector>
#include "helpers/SosButton.h"

// A button looked at every 5 ms, and what came of it.
struct Bench {
  SosButton button;
  uint32_t now;
  bool enabled = true;
  int armed = 0, beeps = 0, sent = 0;
  uint32_t armed_at = 0, sent_at = 0;
  std::vector<uint32_t> beep_at;
  std::vector<int> counts;        // what the screen was given
  std::vector<uint32_t> count_at;

  explicit Bench(uint32_t start = 100000, uint32_t gap = SOS_BUTTON_GAP_MILLIS) : button(gap), now(start) { hold(false, 50); }

  void look(bool pressed) {
    switch (button.update(now, pressed, enabled)) {
      case SOS_BUTTON_ARM: armed++; armed_at = now; beep_at.push_back(now); break;
      case SOS_BUTTON_BEEP: beeps++; beep_at.push_back(now); break;
      case SOS_BUTTON_SEND: sent++; sent_at = now; break;
      default: break;
    }
    if (int count = button.takeCount()) { counts.push_back(count); count_at.push_back(now); }
  }
  void hold(bool pressed, uint32_t millis) {
    for (uint32_t t = 0; t < millis; t += 5) { look(pressed); now += 5; }
  }
  void press(uint32_t millis) { hold(true, millis); }
  void pause(uint32_t millis) { hold(false, millis); }
};

TEST(SosButton, AClickThenFiveSecondsSendsOnce) {
  Bench b;
  b.press(100);
  b.pause(150);
  uint32_t pressed_at = b.now;
  b.press(20000);
  b.pause(1000);
  EXPECT_EQ(1, b.sent);
  EXPECT_EQ(1, b.armed);
  EXPECT_EQ(pressed_at + 5000, b.sent_at);
  EXPECT_LT(b.beep_at.back(), b.sent_at) << "no beep after it was sent";
}

TEST(SosButton, TheScreenCountsDownToTheAlarm) {
  Bench b;
  b.press(100);
  b.pause(150);
  uint32_t pressed_at = b.now;
  b.press(8000);
  b.pause(1000);
  EXPECT_EQ((std::vector<int>{4, 3, 2, 1}), b.counts) << "and not stopped: it was sent";
  EXPECT_EQ(b.armed_at, b.count_at[0]);
  for (int i = 1; i < 4; i++) EXPECT_EQ(pressed_at + 1000 * (i + 1), b.count_at[i]);
}

TEST(SosButton, LetGoTheScreenSaysStoppedOnce) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(2500);
  EXPECT_TRUE(b.button.counting());
  b.pause(1000);
  EXPECT_FALSE(b.button.counting());
  EXPECT_EQ((std::vector<int>{4, 3, -1}), b.counts);
  b.press(100);      // and the next one counts from the start
  b.pause(150);
  b.press(8000);
  EXPECT_EQ((std::vector<int>{4, 3, -1, 4, 3, 2, 1}), b.counts);
}

TEST(SosButton, LetGoAtTheFirstNumberItIsShownAgainTheNextTime) {
  Bench b;
  for (int i = 0; i < 2; i++) {
    b.press(100);
    b.pause(150);
    b.press(700);
    EXPECT_FALSE(b.button.counting()) << "still the screen's own press";
    b.press(300);
    EXPECT_TRUE(b.button.counting());
    b.pause(1000);
  }
  EXPECT_EQ((std::vector<int>{4, -1, 4, -1}), b.counts);
}

TEST(SosButton, SwitchedOffWhileItCountsIsStopped) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(1500);
  b.enabled = false;
  b.press(1000);
  EXPECT_EQ((std::vector<int>{4, -1}), b.counts);
}

TEST(SosButton, NothingIsShownForThePressesThatAreTheScreens) {
  Bench b;
  b.press(8000);     // a long press
  b.pause(1000);
  b.press(100);      // two clicks
  b.pause(150);
  b.press(700);
  b.pause(1000);
  EXPECT_TRUE(b.counts.empty());
}

TEST(SosButton, ASlowScreenMakesTheCountWaitToo) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(1500);
  b.now += 2000;     // not looked at: not counted as held
  b.press(400);
  EXPECT_EQ((std::vector<int>{4}), b.counts);
  b.press(200);
  EXPECT_EQ((std::vector<int>{4, 3}), b.counts);
}

TEST(SosButton, TheCountsText) {
  char out[24];
  sosButtonCountText(4, out, sizeof(out));
  EXPECT_STREQ("SOS in 4", out);
  sosButtonCountText(1, out, sizeof(out));
  EXPECT_STREQ("SOS in 1", out);
  sosButtonCountText(-1, out, sizeof(out));
  EXPECT_STREQ("SOS stopped", out);
}

TEST(SosButton, AHoldAloneIsTheScreensLongPress) {
  Bench b;
  b.press(20000);
  b.pause(1000);
  EXPECT_EQ(0, b.sent);
  EXPECT_EQ(0, b.armed) << "the screen must not be told to forget it";
}

TEST(SosButton, ReleasedAt4900SendsNothing) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(4900);
  b.pause(3000);
  EXPECT_EQ(0, b.sent);
  EXPECT_EQ(1, b.armed);
}

TEST(SosButton, ReleasedJustBeforeTheEndSendsNothing) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(4990);   // the release is not yet debounced when the 5 s are over
  b.pause(3000);
  EXPECT_EQ(0, b.sent);
}

TEST(SosButton, AnAbortedHoldIsNoClickForTheNext) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(3000);
  b.pause(150);
  b.press(6000);
  EXPECT_EQ(0, b.sent);
}

TEST(SosButton, TooLongAPauseIsTwoSeparatePresses) {
  Bench b;
  b.press(100);
  b.pause(285);
  b.press(8000);
  EXPECT_EQ(0, b.sent);
  EXPECT_EQ(0, b.armed);

  Bench in_time;
  in_time.press(100);
  in_time.pause(280);
  in_time.press(8000);
  EXPECT_EQ(1, in_time.sent);
}

TEST(SosButton, TheCallersOwnWindow) {
  Bench b(100000, 500);
  b.press(100);
  b.pause(450);
  b.press(8000);
  EXPECT_EQ(1, b.sent);
}

TEST(SosButton, ALongFirstPressIsNoClick) {
  Bench b;
  b.press(600);
  b.pause(150);
  b.press(8000);
  EXPECT_EQ(0, b.sent);
}

TEST(SosButton, OffNeverSends) {
  Bench b;
  b.enabled = false;
  b.press(100);
  b.pause(150);
  b.press(8000);
  EXPECT_EQ(0, b.sent);
  EXPECT_EQ(0, b.armed);
}

TEST(SosButton, SwitchedOffDuringTheHoldEndsIt) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(3000);
  b.enabled = false;
  b.press(10);
  b.enabled = true;
  b.press(8000);
  EXPECT_EQ(0, b.sent);
}

TEST(SosButton, ABouncingContactIsNotAClick) {
  Bench b;
  b.press(10);   // the contact bounces as it closes
  b.pause(10);
  b.press(10);
  b.pause(5);
  b.press(8000);
  b.pause(10);   // and as it opens
  b.press(10);
  b.pause(1000);
  EXPECT_EQ(0, b.sent);
  EXPECT_EQ(0, b.armed);
}

TEST(SosButton, ABounceDuringTheHoldDoesNotEndIt) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(2000);
  b.pause(10);
  b.press(4000);
  EXPECT_EQ(1, b.sent);
}

TEST(SosButton, DoubleClicksStayTheScreens) {
  Bench b;
  for (int i = 0; i < 5; i++) {
    b.press(100);
    b.pause(150);
    b.press(i * 100);
    b.pause(1000);
  }
  EXPECT_EQ(0, b.armed);
  EXPECT_EQ(0, b.sent);
}

TEST(SosButton, ArmsBeforeTheScreensLongPress) {
  Bench b;
  b.press(100);
  b.pause(150);
  uint32_t pressed_at = b.now;
  b.press(2000);
  EXPECT_EQ(1, b.armed);
  EXPECT_LT(b.armed_at - pressed_at, 1000u) << "user_btn's long press is 1000 ms";
}

TEST(SosButton, BeepsFasterAndFaster) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(5000);
  ASSERT_GT(b.beep_at.size(), 8u);
  for (size_t i = 2; i < b.beep_at.size(); i++) {
    EXPECT_LE(b.beep_at[i] - b.beep_at[i - 1], b.beep_at[i - 1] - b.beep_at[i - 2]);
  }
  size_t n = b.beep_at.size();
  EXPECT_LT(2 * (b.beep_at[n - 1] - b.beep_at[n - 2]), b.beep_at[1] - b.beep_at[0]);
}

TEST(SosButton, TimeItWasNotLookedAtIsNotHeld) {
  Bench b;
  b.press(100);
  b.pause(150);
  b.press(1000);
  b.now += 10000;   // the screen refreshes; the button may have been let go meanwhile
  b.press(3900);
  EXPECT_EQ(0, b.sent);
  b.press(200);
  EXPECT_EQ(1, b.sent);
}

TEST(SosButton, AcrossTheMillisWrap) {
  // the wrap at every 50 ms of the gesture: in the click, the pause, the hold
  for (uint32_t before = 50; before < 5400; before += 50) {
    Bench b(0u - before);
    b.press(100);
    b.pause(150);
    uint32_t pressed_at = b.now;
    b.press(4900);
    EXPECT_EQ(0, b.sent) << before;
    b.press(1000);
    EXPECT_EQ(1, b.sent) << before;
    EXPECT_EQ(5000u, b.sent_at - pressed_at) << before;
    EXPECT_GT(b.beeps, 8) << before;
    EXPECT_LT(b.beeps, 20) << before;
  }
}

// What a loop would do with a save that is due all the time: when does it start?
static uint32_t firstSaveAfter(SosButtonUse& use, uint32_t now, uint32_t within) {
  for (uint32_t t = 0; t < within; t += 5) {
    if (!use.busy(now + t)) return t;
  }
  return within;
}

TEST(SosButtonUse, NoSaveStartsDuringTheWholeAlarm) {
  for (uint32_t start : { 100000u, 0xFFFFFFFFu - 2000u }) {   // the second across the millis() wrap
    SosButtonUse use;
    EXPECT_FALSE(use.busy(start));
    for (uint32_t t = 0; t < 6500; t += 5) {   // a click of 0.5 s, the longest pause, 5.5 s of hold
      use.seen(start + t, t < 500 || t >= 1000);
      ASSERT_TRUE(use.busy(start + t)) << t;
    }
    EXPECT_EQ(995u, firstSaveAfter(use, start + 6500, 60000)) << "a second after it was last pressed";
  }
}

TEST(SosButtonUse, AButtonThatIsStuckHoldsNothingBack) {
  SosButtonUse use;
  uint32_t free_from = 0;
  for (uint32_t t = 0; t < 60000; t += 5) {
    use.seen(500000 + t, true);
    if (!free_from && !use.busy(500000 + t)) free_from = t;
    if (free_from) ASSERT_FALSE(use.busy(500000 + t)) << t;
  }
  EXPECT_EQ(10000u, free_from);
  use.seen(570000, true);
  EXPECT_TRUE(use.busy(570000)) << "let go and pressed again: a new press";
}

TEST(SosButtonUse, AButtonNobodyTouchesHoldsNothingBack) {
  SosButtonUse use;
  for (uint32_t t = 0; t < 3000; t += 5) {
    use.seen(500000 + t, false);   // also what a radio with the alarm by button off gives
    ASSERT_FALSE(use.busy(500000 + t)) << t;
  }
}

TEST(SosButtonUse, AStuckButtonHoldsNothingBackWithASlowScreenEither) {
  SosButtonUse use;
  uint32_t t = 0;
  while (t < 10000) { use.seen(500000 + t, true); t += t % 1000 == 0 ? 120 : 5; }   // a slow draw every second
  for (; t < 60000; t += t % 1000 == 0 ? 120 : 5) {
    use.seen(500000 + t, true);
    ASSERT_FALSE(use.busy(500000 + t)) << t;
  }
}

TEST(SosButtonUse, TwoButtonsBothCount) {
  SosButtonUse use;
  for (uint32_t t = 0; t < 3000; t += 5) {
    use.seen(500000 + t, true);
    use.seen(500000 + t, false);   // the other one, which nobody touches
    ASSERT_TRUE(use.busy(500000 + t));
  }
}

TEST(SosButton, TheLineOnTheScreen) {
  char text[24];
  sosButtonText(0, text, sizeof(text));
  EXPECT_STREQ("SOS sent", text);
  sosButtonText(42, text, sizeof(text));
  EXPECT_STREQ("SOS: wait 42 s", text);
  sosButtonText(-1, text, sizeof(text));
  EXPECT_STREQ("SOS not sent", text);
}

TEST(SosButton, TheSettingIsOnOrOff) {
  EXPECT_EQ(1, sosButtonParse("on"));
  EXPECT_EQ(0, sosButtonParse("off"));
  for (const char* bad : { "", "o", "ON", "1", "on ", "offf" }) EXPECT_EQ(-1, sosButtonParse(bad)) << bad;
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
