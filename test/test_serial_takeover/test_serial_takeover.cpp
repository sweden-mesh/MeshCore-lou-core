#include <gtest/gtest.h>
#define LOU_COMPANION 1
#include "helpers/MultiSerialInterface.h"

// Slots as a combined companion has them.
static const int BLE = 0, USB = 1, WIFI = 2;

TEST(SerialTakeover, NobodyIsThereAtStart) {
  SerialTakeover t;
  EXPECT_EQ(-1, t.active());
  t.seen(BLE, true, false);
  t.seen(USB, false, true);   // a serial port always says connected: that alone is nobody
  EXPECT_EQ(-1, t.active());
  EXPECT_FALSE(t.isActive(USB));
  EXPECT_FALSE(t.isActive(-1));
}

TEST(SerialTakeover, APhoneThatConnectsIsTalkedTo) {
  SerialTakeover t;
  t.seen(BLE, true, false);
  t.seen(BLE, true, true);
  EXPECT_EQ(BLE, t.active());
  t.seen(BLE, true, true);    // staying connected changes nothing
  EXPECT_EQ(BLE, t.active());
}

TEST(SerialTakeover, APhoneThatLeavesIsNobody) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.seen(BLE, true, false);
  EXPECT_EQ(-1, t.active());
}

TEST(SerialTakeover, AFrameOnUsbTakesOverFromThePhone) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(USB);
  EXPECT_EQ(USB, t.active());
  t.seen(BLE, true, true);    // the phone is still linked, and no longer the one
  EXPECT_EQ(USB, t.active());
}

TEST(SerialTakeover, ThePhoneTakesBackByTalking) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(USB);
  t.frameFrom(BLE);
  EXPECT_EQ(BLE, t.active());
}

TEST(SerialTakeover, ThePhoneTakesBackByConnectingAgain) {
  SerialTakeover t;
  t.frameFrom(USB);
  t.seen(BLE, true, false);
  EXPECT_EQ(USB, t.active());
  t.seen(BLE, true, true);
  EXPECT_EQ(BLE, t.active());
}

TEST(SerialTakeover, APhoneLeavingWhileUsbIsTheOneChangesNothing) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(USB);
  t.seen(BLE, true, false);
  EXPECT_EQ(USB, t.active());
}

TEST(SerialTakeover, UsbStaysTheOneUntilAnotherTakesOver) {
  SerialTakeover t;
  t.frameFrom(USB);
  for (int i = 0; i < 100; i++) t.seen(USB, false, true);
  EXPECT_EQ(USB, t.active());
  t.seen(WIFI, true, true);
  EXPECT_EQ(WIFI, t.active());
}

TEST(SerialTakeover, AConnectionSwitchedOffIsNobody) {
  SerialTakeover t;
  t.seen(WIFI, true, true);
  t.gone(WIFI);
  EXPECT_EQ(-1, t.active());
  t.seen(WIFI, true, true);   // and it can come back
  EXPECT_EQ(WIFI, t.active());
  t.frameFrom(USB);
  t.gone(WIFI);               // switching off another one leaves the active one alone
  EXPECT_EQ(USB, t.active());
}

// The first frame may come before the loop has seen the connection: whoever talks is kept, and only
// a connection that was seen and then ends lets go of the radio.
TEST(SerialTakeover, AFrameBeforeTheConnectionIsSeenCounts) {
  SerialTakeover t;
  t.frameFrom(1);
  t.seen(1, true, false);
  EXPECT_EQ(1, t.active());
  t.seen(1, true, true);
  t.seen(1, true, false);
  EXPECT_EQ(-1, t.active());
}

TEST(SerialTakeover, SlotsOutOfRangeAreIgnored) {
  SerialTakeover t;
  t.frameFrom(SERIAL_TAKEOVER_MAX);
  t.frameFrom(-1);
  t.seen(SERIAL_TAKEOVER_MAX, true, true);
  t.gone(SERIAL_TAKEOVER_MAX);
  EXPECT_EQ(-1, t.active());
}

// lou-25: the side that takes over is told once that messages wait.
TEST(SerialTakeover, ATakeoverIsToldOnce) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(BLE);
  EXPECT_FALSE(t.takenOver());   // the first one there took over from nobody
  t.frameFrom(USB);
  EXPECT_TRUE(t.takenOver());
  EXPECT_FALSE(t.takenOver());
  t.frameFrom(USB);
  EXPECT_FALSE(t.takenOver());
  t.frameFrom(BLE);              // and back
  EXPECT_TRUE(t.takenOver());
}

TEST(SerialTakeover, TheSamePhoneComingBackIsNoTakeover) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.seen(BLE, true, false);
  t.seen(BLE, true, true);
  t.frameFrom(BLE);
  EXPECT_FALSE(t.takenOver());
}

TEST(SerialTakeover, AComputerThatTalksAfterThePhoneLeftTookOver) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.seen(BLE, true, false);
  t.frameFrom(USB);
  EXPECT_TRUE(t.takenOver());
}

TEST(SerialTakeover, APhoneThatConnectsWhileUsbHasTheRadioTookOver) {
  SerialTakeover t;
  t.frameFrom(USB);
  t.seen(BLE, true, true);
  t.frameFrom(BLE);
  EXPECT_TRUE(t.takenOver());
}

TEST(SerialTakeover, OnlyATakeoverWithSomethingWaitingIsTold) {
  EXPECT_TRUE(tellOfWaiting(true, 1));
  EXPECT_TRUE(tellOfWaiting(true, 40));
  EXPECT_FALSE(tellOfWaiting(true, 0));
  EXPECT_FALSE(tellOfWaiting(false, 3));
}

// The same through the interface the companion talks to.
class FakeLink : public BaseSerialInterface {
public:
  bool on = true, peer = false;
  int in = 0, written = 0;
  void enable() override { on = true; }
  void disable() override { on = false; }
  bool isEnabled() const override { return on; }
  bool isConnected() const override { return peer; }
  bool isWriteBusy() const override { return false; }
  size_t writeFrame(const uint8_t[], size_t len) override { written++; return len; }
  size_t checkRecvFrame(uint8_t dest[]) override { if (in == 0) return 0; in--; dest[0] = 10; return 1; }
};

TEST(MultiSerial, ThePhoneThatTakesTheRadioBackIsTheOneTold) {
  FakeLink ble, usb;
  MultiSerialInterface m;
  m.addInterface(InterfaceType::Bluetooth, &ble);
  m.addInterface(InterfaceType::USB, &usb);
  m.enable();
  uint8_t f[4];
  ble.peer = true;
  m.loop();
  ble.in = 1;
  EXPECT_EQ(1u, m.checkRecvFrame(f));
  EXPECT_FALSE(m.takenOver());
  usb.in = 1;
  EXPECT_EQ(1u, m.checkRecvFrame(f));
  EXPECT_TRUE(m.takenOver());
  m.loop();
  EXPECT_FALSE(m.takenOver());   // the phone is still linked: that alone takes nothing back
  ble.in = 1;
  EXPECT_EQ(1u, m.checkRecvFrame(f));
  EXPECT_TRUE(m.takenOver());
  m.writeFrame(f, 1);
  EXPECT_EQ(1, ble.written);
  EXPECT_EQ(0, usb.written);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
