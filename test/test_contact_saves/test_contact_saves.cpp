// When an advert is worth a write (helpers/ContactSaves.h), on the real BaseChatMesh::onAdvertRecv.
#define MAX_GROUP_CHANNELS 40
#include <gtest/gtest.h>
#include <cstring>
#include <string>
#include <vector>

#include "Dispatcher.cpp"
#include "Mesh.cpp"
#include "helpers/AdvertDataHelpers.cpp"
#include "helpers/BaseChatMesh.cpp"
#include "helpers/ContactSaves.h"
#include "helpers/OwnAdvertTime.h"

void StrHelper::strncpy(char* dest, const char* src, size_t buf_sz) {
  if (buf_sz == 0) return;
  std::strncpy(dest, src, buf_sz - 1);
  dest[buf_sz - 1] = 0;
}

namespace mesh {
Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
bool Identity::verify(const uint8_t*, const uint8_t*, int) const { return true; }
LocalIdentity::LocalIdentity() : Identity() { memset(prv_key, 0, sizeof(prv_key)); }
void LocalIdentity::sign(uint8_t* sig, const uint8_t*, int) const { memset(sig, 0, SIGNATURE_SIZE); }
void LocalIdentity::calcSharedSecret(uint8_t* secret, const uint8_t* other) const { for (int i = 0; i < PUB_KEY_SIZE; i++) secret[i] = pub_key[i] ^ other[i]; }
}  // namespace mesh

namespace {

class DummyRadio : public mesh::Radio {
public:
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int) override { return 10; }
  float packetScore(float, int) override { return 1.0f; }
  bool startSendRaw(const uint8_t*, int) override { return true; }
  bool isSendComplete() override { return true; }
  void onSendFinished() override {}
  bool isInRecvMode() const override { return true; }
};

class DummyMillis : public mesh::MillisecondClock {
public:
  unsigned long getMillis() override { return 1000; }
};

class DummyRNG : public mesh::RNG {
public:
  void random(uint8_t* dest, size_t len) override { memset(dest, 0x42, len); }
};

class DummyRTC : public mesh::RTCClock {
public:
  uint32_t now = 1800000000;
  bool stands = false;
  uint32_t getCurrentTime() override { return stands ? now : now++; }   // each stamp is a new one
  void setCurrentTime(uint32_t time) override { now = time; }
};

class DummyPackets : public mesh::PacketManager {
public:
  bool room = false;
  int sent = 0;
  mesh::Packet packet;
  mesh::Packet* allocNew() override { return room ? &packet : nullptr; }
  void free(mesh::Packet*) override {}
  void queueOutbound(mesh::Packet*, uint8_t, uint32_t) override { sent++; }
  mesh::Packet* getNextOutbound(uint32_t) override { return nullptr; }
  int getOutboundCount(uint32_t) const override { return 0; }
  int getOutboundTotal() const override { return 0; }
  int getFreeCount() const override { return 16; }
  mesh::Packet* getOutboundByIdx(int) override { return nullptr; }
  mesh::Packet* removeOutboundByIdx(int) override { return nullptr; }
  void queueInbound(mesh::Packet*, uint32_t) override {}
  mesh::Packet* getNextInbound(uint32_t) override { return nullptr; }
};

class DummyTables : public mesh::MeshTables {
public:
  bool wasSeen(const mesh::Packet*) override { return false; }
  void markSeen(const mesh::Packet*) override {}
  void clear(const mesh::Packet*) override {}
};

enum Outcome { DROPPED, SOON, TIMES };

// Asks where the companion asks; that MyMesh does so is checked in its source, further down.
class Companion : public BaseChatMesh {
public:
  ContactSaves saves;
  Outcome outcome = DROPPED;
  int kept_writes = 0;
  bool just_added = false;
  std::vector<uint8_t> kept;

  Companion(mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng, mesh::RTCClock& rtc,
            mesh::PacketManager& mgr, mesh::MeshTables& tables)
      : BaseChatMesh(radio, ms, rng, rtc, mgr, tables) {}

  void onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* data, size_t len) override {
    saves.advertComes(lookupContactByPubKey(id.pub_key, PUB_KEY_SIZE));
    outcome = DROPPED;
    BaseChatMesh::onAdvertRecv(packet, id, timestamp, data, len);
  }
  void onDiscoveredContact(ContactInfo& contact, bool is_new, uint8_t, const uint8_t*) override {
    if (!is_new) outcome = saves.advertIsNews(contact, 1000) ? SOON : TIMES;
  }
  bool putBlobByKey(const uint8_t*, int, const uint8_t src[], int len) override {
    if (advertKeptIsGood(kept.data(), (int)kept.size(), src, len)) return true;
    kept.assign(src, src + len);
    kept_writes++;
    const ContactInfo* c = lookupContactByPubKey(&src[advertKeyAt(src)], PUB_KEY_SIZE);
    just_added = c && c->last_advert_timestamp == advertTimeOf(src, len);
    return true;
  }

  std::vector<uint32_t> own;
  void onSelfAdvert(const mesh::Packet* advert) override {
    uint32_t t;
    memcpy(&t, &advert->payload[PUB_KEY_SIZE], 4);
    own.push_back(t);
  }

  using BaseChatMesh::resetChannels;
  using BaseChatMesh::bootstrapRTCfromContacts;
  using BaseChatMesh::forgetSharedSecrets;
  ContactInfo* processAck(const uint8_t*) override { return nullptr; }
  void onContactPathUpdated(const ContactInfo&) override {}
  void onMessageRecv(const ContactInfo&, mesh::Packet*, uint32_t, const char*) override {}
  void onCommandDataRecv(const ContactInfo&, mesh::Packet*, uint32_t, const char*) override {}
  void onCLICommandRecv(const ContactInfo&, mesh::Packet*, uint32_t, const char*, char*) override {}
  void onSignedMessageRecv(const ContactInfo&, mesh::Packet*, uint32_t, const uint8_t*, const char*) override {}
  void onChannelMessageRecv(const mesh::GroupChannel&, mesh::Packet*, uint32_t, const char*) override {}
  uint8_t onContactRequest(const ContactInfo&, uint32_t, const uint8_t*, uint8_t, uint8_t*) override { return 0; }
  void onContactResponse(const ContactInfo&, const uint8_t*, uint8_t) override {}
  uint32_t calcFloodTimeoutMillisFor(uint32_t) const override { return 1000; }
  uint32_t calcDirectTimeoutMillisFor(uint32_t, uint8_t) const override { return 1000; }
  void onSendTimeout() override {}
};

struct Advert {
  uint8_t type = ADV_TYPE_REPEATER;
  std::string name = "SE-JKG-Habo";
  bool place = true;
  double lat = 57.9, lon = 14.07;
  uint8_t hops = 0;
};

struct Fixture {
  DummyRadio radio;
  DummyMillis ms;
  DummyRNG rng;
  DummyRTC rtc;
  DummyPackets mgr;
  DummyTables tables;
  Companion chat{radio, ms, rng, rtc, mgr, tables};

  Outcome hear(uint32_t time, const Advert& a = Advert(), uint8_t key = 0x31) {
    mesh::Packet pkt;
    pkt.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
    pkt.setPathHashSizeAndCount(3, a.hops);
    memset(pkt.path, 0xA0 + a.hops, sizeof(pkt.path));
    memset(pkt.payload, key, PUB_KEY_SIZE);
    memcpy(&pkt.payload[PUB_KEY_SIZE], &time, 4);
    memset(&pkt.payload[PUB_KEY_SIZE + 4], (uint8_t)time, SIGNATURE_SIZE);   // a new time, a new signature
    const int at = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE;
    int n;
    if (a.place) { AdvertDataBuilder b(a.type, a.name.c_str(), a.lat, a.lon); n = b.encodeTo(&pkt.payload[at]); }
    else { AdvertDataBuilder b(a.type, a.name.c_str()); n = b.encodeTo(&pkt.payload[at]); }
    pkt.payload_len = at + n;
    mesh::Identity id;
    memcpy(id.pub_key, pkt.payload, PUB_KEY_SIZE);
    chat.onAdvertRecv(&pkt, id, time, &pkt.payload[at], n);
    return chat.outcome;
  }
};

const uint32_t T = 1800000000;

ContactInfo contact() {
  ContactInfo c;
  memset((void*)&c, 0, sizeof(c));
  c.type = ADV_TYPE_CHAT;
  strcpy(c.name, "Alice");
  c.flags = 1;
  c.out_path_len = 2;
  c.out_path[0] = 7;
  c.gps_lat = 57900000;
  c.gps_lon = 14070000;
  c.last_advert_timestamp = T;
  c.lastmod = T;
  return c;
}

}  // namespace

TEST(OnlyTimes, TheSameAdvertWithANewTimeWaits) {
  Fixture f;
  EXPECT_EQ(SOON, f.hear(T)) << "a new contact";
  EXPECT_EQ(TIMES, f.hear(T + 60));
  EXPECT_EQ(TIMES, f.hear(T + 120));
}

TEST(OnlyTimes, WhatTheOwnerChangedIsSavedSoonOnce) {
  Fixture f;
  Advert a;
  uint32_t t = T;
  f.hear(t, a);
  a.name = "SE-JKG-Habo-2";
  EXPECT_EQ(SOON, f.hear(++t, a)) << "name";
  EXPECT_EQ(TIMES, f.hear(++t, a));
  a.lat = 57.8;
  EXPECT_EQ(SOON, f.hear(++t, a)) << "latitude";
  EXPECT_EQ(TIMES, f.hear(++t, a));
  a.lon = 14.2;
  EXPECT_EQ(SOON, f.hear(++t, a)) << "longitude";
  EXPECT_EQ(TIMES, f.hear(++t, a));
  a.type = ADV_TYPE_ROOM;
  EXPECT_EQ(SOON, f.hear(++t, a)) << "type";
  EXPECT_EQ(TIMES, f.hear(++t, a));
}

TEST(OnlyTimes, AnOldAdvertPlayedAgainAsksForNothing) {
  Fixture f;
  f.hear(T);
  EXPECT_EQ(DROPPED, f.hear(T));
  EXPECT_EQ(DROPPED, f.hear(T - 1));
}

// A power cut takes the times of the last hour back, or day. An advert from that time is then taken once
// more, and can bring nothing that is not in the file already.
TEST(OnlyTimes, AnAdvertFromTheLostHourBringsNothingBack) {
  Fixture f;
  Advert a;
  f.hear(T, a);
  a.name = "New name";
  f.hear(T + 10, a);   // saved at once, with its time
  ContactInfo* c = f.chat.lookupContactByPubKey(std::vector<uint8_t>(PUB_KEY_SIZE, 0x31).data(), PUB_KEY_SIZE);
  ASSERT_NE(nullptr, c);
  const ContactInfo saved = *c;
  f.hear(T + 600, a);
  *c = saved;
  EXPECT_EQ(DROPPED, f.hear(T)) << "the one with the old name";
  EXPECT_EQ(TIMES, f.hear(T + 600, a));
  EXPECT_STREQ("New name", c->name);
}

TEST(OnlyTimes, ANameTooLongForTheListIsNotNewEachTime) {
  Fixture f;
  Advert a;
  a.place = false;
  a.name = std::string(31, 'x');
  f.hear(T, a);
  EXPECT_EQ(TIMES, f.hear(T + 1, a));
}

TEST(OnlyTimes, AContactThatWasOnlyAskedAnonymouslyIsNew) {
  Fixture f;
  ContactInfo anon;
  memset((void*)&anon, 0, sizeof(anon));
  memset(anon.id.pub_key, 0x31, PUB_KEY_SIZE);
  anon.type = ADV_TYPE_NONE;
  ASSERT_TRUE(f.chat.addContact(anon));
  EXPECT_EQ(SOON, f.hear(T));
}

TEST(OnlyTimes, EveryKeptFieldCounts) {
  const ContactInfo a = contact();
  ContactInfo b = a;
  b.last_advert_timestamp++;
  b.lastmod++;
  EXPECT_TRUE(contactOnlyTimesNew(a, b));
  b = a; b.type = ADV_TYPE_ROOM;   EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.flags = 0;              EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.name[4] = 'a';          EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.gps_lat++;              EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.gps_lon++;              EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.out_path_len = 1;       EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.out_path[0] = 8;        EXPECT_FALSE(contactOnlyTimesNew(a, b));
  b = a; b.sync_since++;           EXPECT_FALSE(contactOnlyTimesNew(a, b)) << "how far a room is read";
  b = a; b.name[20] = 'z';         EXPECT_TRUE(contactOnlyTimesNew(a, b)) << "what follows the name's end is not the name";
  ContactInfo none = a;
  none.type = ADV_TYPE_NONE;
  b = none;                        EXPECT_FALSE(contactOnlyTimesNew(none, b)) << "not a saved contact";
}

const uint32_t MINUTE = 60000UL;

TEST(TimesWait, EndsAnHourAfterTheFirstHoweverManyFollow) {
  for (uint32_t start : {1000UL, 0xFFFFFFFFUL - 1000UL}) {   // also across the ESP32's wrap
    ContactSaves w;
    int saves = 0;
    for (uint32_t s = 0; s < 3600; s++) {
      w.timesMoved(start + s * 1000);
      saves += w.saveNow(start + s * 1000, false);
    }
    EXPECT_EQ(0, saves);
    EXPECT_TRUE(w.timesWait());
    EXPECT_FALSE(w.holdsBack()) << "a real change in that hour gets its 5 s";
    EXPECT_TRUE(w.saveNow(start + 60 * MINUTE, false));
    w.saved(true, start + 60 * MINUTE);
    EXPECT_FALSE(w.waiting());
    EXPECT_FALSE(w.saveNow(start + 60 * MINUTE + 1, false)) << "once";
  }
}

TEST(TimesWait, TheNrf52sEarlyWrapEndsItEarlyNotNever) {
  ContactSaves w;
  w.timesMoved(4194304000UL - 1000);   // millis() goes from 4194303999 to 0
  EXPECT_FALSE(w.saveNow(4194303999UL, false));
  EXPECT_TRUE(w.saveNow(0, false));
}

TEST(TimesWait, AnyOtherSaveTakesTheTimesWithIt) {
  ContactSaves w;
  w.timesMoved(1000);
  EXPECT_TRUE(w.saveNow(9000, true));
  w.saved(true, 9000);
  EXPECT_FALSE(w.waiting());
  EXPECT_FALSE(w.saveNow(1000 + 61 * MINUTE, false));
}

TEST(FailedSave, IsTriedAgainEverMoreSeldomAndNeverForgotten) {
  ContactSaves w;
  uint32_t t = 5000;
  EXPECT_TRUE(w.saveNow(t, true));
  for (uint32_t minutes : {1u, 2u, 4u, 8u, 16u, 16u, 16u}) {
    w.saved(false, t);
    EXPECT_TRUE(w.waiting());
    EXPECT_TRUE(w.holdsBack());
    const uint32_t changed = minutes < 4 ? minutes : 4;
    EXPECT_FALSE(w.saveNow(t + changed * MINUTE - 1, true)) << "a change made since then does not get its 5 s";
    EXPECT_TRUE(w.saveNow(t + changed * MINUTE, true)) << "but waits 4 minutes at most";
    EXPECT_FALSE(w.saveNow(t + minutes * MINUTE - 1, false)) << minutes;
    t += minutes * MINUTE;
    EXPECT_TRUE(w.saveNow(t, false)) << minutes;
  }
  for (int i = 0; i < 300; i++) w.saved(false, t);
  EXPECT_FALSE(w.saveNow(t + 16 * MINUTE - 1, false));
  EXPECT_TRUE(w.saveNow(t + 16 * MINUTE, false));
  w.saved(true, t);
  EXPECT_FALSE(w.waiting());
  EXPECT_FALSE(w.holdsBack());
  EXPECT_TRUE(w.saveNow(t + 5000, true)) << "as before the first failure";
}

TEST(FailedSave, OfTheChannelsIsTriedAgainUntilItWorks) {
  for (uint32_t start : {0UL, 0xFFFFFFFFUL - 1000UL}) {
    FailedSaves f;
    f.saved(true, start);
    EXPECT_FALSE(f.any());
    EXPECT_FALSE(f.due(start + 60 * MINUTE)) << "nothing failed";
    f.saved(false, start);
    EXPECT_TRUE(f.any());
    EXPECT_FALSE(f.due(start + MINUTE - 1));
    EXPECT_TRUE(f.due(start + MINUTE));
    f.saved(false, start + MINUTE);
    EXPECT_FALSE(f.due(start + 3 * MINUTE - 1));
    EXPECT_TRUE(f.due(start + 3 * MINUTE));
    f.saved(true, start + 3 * MINUTE);
    EXPECT_FALSE(f.any());
    f.saved(false, start);
    f.forget();
    EXPECT_FALSE(f.any());
    EXPECT_FALSE(f.due(start + 60 * MINUTE));
  }
}

TEST(FailedSave, TheHoursSaveIsKeptToo) {
  ContactSaves w;
  w.timesMoved(0);
  ASSERT_TRUE(w.saveNow(60 * MINUTE, false));
  w.saved(false, 60 * MINUTE);
  EXPECT_TRUE(w.waiting());
  EXPECT_TRUE(w.saveNow(61 * MINUTE, false));
}

const uint32_t LEFT_FOR = 23 * 60 * MINUTE;

TEST(TimesLeft, AreWrittenWhenTheDayIsOverHoweverOftenItIsSaved) {
  for (uint32_t start : {1000UL, 0xFFFFFFFFUL - 1000UL}) {
    ContactSaves w;
    w.saved(true, start, true);
    EXPECT_TRUE(w.waiting()) << "a power-off writes them";
    EXPECT_FALSE(w.holdsBack());
    EXPECT_FALSE(w.timesWait()) << "the newest stamp is written: an app's sync has nothing to save";
    for (uint32_t h = 1; h < 23; h++) {
      w.timesMoved(start + (h - 1) * 60 * MINUTE);
      EXPECT_TRUE(w.saveNow(start + h * 60 * MINUTE, false));
      EXPECT_FALSE(w.leftDue(start + h * 60 * MINUTE)) << h;
      w.saved(true, start + h * 60 * MINUTE, true);
    }
    EXPECT_FALSE(w.saveNow(start + LEFT_FOR - 1, false));
    EXPECT_TRUE(w.saveNow(start + LEFT_FOR, false));
    EXPECT_TRUE(w.leftDue(start + LEFT_FOR));
    w.saved(true, start + LEFT_FOR, false);
    EXPECT_FALSE(w.waiting());
    EXPECT_FALSE(w.saveNow(start + 3 * LEFT_FOR, false)) << "once";
    w.saved(true, start + LEFT_FOR + 5000, true);
    EXPECT_FALSE(w.leftDue(start + 2 * LEFT_FOR + 4999)) << "a new day";
    EXPECT_TRUE(w.leftDue(start + 2 * LEFT_FOR + 5000));
  }
}

TEST(TimesLeft, AFailedSaveForgetsNeitherThemNorTheirDay) {
  ContactSaves w;
  w.saved(true, 0, true);
  w.saved(false, 1000, false);
  EXPECT_FALSE(w.leftDue(LEFT_FOR - 1));
  EXPECT_TRUE(w.leftDue(LEFT_FOR));
  w.saved(false, LEFT_FOR, false);
  EXPECT_FALSE(w.saveNow(LEFT_FOR + MINUTE, false)) << "the second failure's wait, not at once";
  EXPECT_TRUE(w.saveNow(LEFT_FOR + 2 * MINUTE, false));
  EXPECT_TRUE(w.leftDue(LEFT_FOR + 2 * MINUTE)) << "it is to write everything still";
  w.saved(true, LEFT_FOR + 2 * MINUTE, false);
  EXPECT_FALSE(w.waiting());
}

TEST(TimesLeft, WhereTheListIsOneFileThereAreNone) {
  ContactSaves w;
  w.timesMoved(0);
  ASSERT_TRUE(w.saveNow(60 * MINUTE, false));
  w.saved(true, 60 * MINUTE);
  EXPECT_FALSE(w.waiting());
  EXPECT_FALSE(w.saveNow(60 * MINUTE + LEFT_FOR, false));
}

TEST(ErasedList, NothingOfItWaits) {
  ContactSaves w;
  w.timesMoved(0);
  w.saved(true, 0, true);
  w.saved(false, 0);
  w.forget();
  EXPECT_FALSE(w.waiting());
  EXPECT_FALSE(w.saveNow(120 * MINUTE, false));
}

TEST(ErasedList, IsTheFileInUse) {
  EXPECT_TRUE(contactsFileRemoved("/contacts3", false, false));
  EXPECT_TRUE(contactsFileRemoved("contacts3", false, false));
  EXPECT_TRUE(contactsFileRemoved("/contacts3", true, true));
  EXPECT_FALSE(contactsFileRemoved("/contacts3", false, true)) << "an old one beside the key; the list in use is there still";
  EXPECT_FALSE(contactsFileRemoved("/channels2", true, true));
  EXPECT_FALSE(contactsFileRemoved("/contacts3.old", false, false));
  EXPECT_TRUE(contactsFileRemoved("/contacts3.1", true, true));
  EXPECT_TRUE(contactsFileRemoved("contacts3.7", true, true));
  EXPECT_FALSE(contactsFileRemoved("/contacts3.1", false, true));
  EXPECT_FALSE(contactsFileRemoved("/contacts3.1", false, false)) << "a board with one file has no parts";
  for (const char* other : {"/contacts3.", "/contacts3.0", "/contacts3.10", "/contacts31", "/contacts", ""}) EXPECT_FALSE(contactsFileRemoved(other, true, true)) << other;
}

TEST(ErasedChannels, IsTheirFileInUse) {
  EXPECT_TRUE(channelsFileRemoved("/channels2", false, false));
  EXPECT_TRUE(channelsFileRemoved("channels2", true, true));
  EXPECT_FALSE(channelsFileRemoved("/channels2", false, true)) << "an old one beside the key";
  for (const char* other : {"/channels", "/channels20", "/contacts3", "/", ""}) EXPECT_FALSE(channelsFileRemoved(other, true, true)) << other;
}

TEST(ErasedChannels, LeaveNothingInMemoryAndTheFirstPlaceIsFree) {
  Fixture f;
  const char* psk = "izOH6cXN6mrJ5e26oRXNcg==";
  ASSERT_NE(nullptr, f.chat.addChannel("Public", psk));
  ASSERT_NE(nullptr, f.chat.addChannel("Second", psk));
  ChannelDetails ch;
  ASSERT_TRUE(f.chat.getChannel(1, ch));
  ASSERT_TRUE(f.chat.setChannel(MAX_GROUP_CHANNELS - 1, ch));
  f.chat.resetChannels();
  const ChannelDetails none = {};
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    ASSERT_TRUE(f.chat.getChannel(i, ch));
    EXPECT_EQ(0, memcmp(&none, &ch, sizeof(ch))) << i;
  }
  ASSERT_NE(nullptr, f.chat.addChannel("Public", psk));
  ASSERT_TRUE(f.chat.getChannel(0, ch));
  EXPECT_STREQ("Public", ch.name);
}

// An app that still shows a list that was erased here: its text must not go out under a key that everyone knows.
TEST(ErasedChannels, NothingIsSentOnAnEmptyPlace) {
  Fixture f;
  ASSERT_NE(nullptr, f.chat.addChannel("Public", "izOH6cXN6mrJ5e26oRXNcg=="));
  ChannelDetails ch;
  uint8_t data[4] = {1, 2, 3, 4};
  ASSERT_TRUE(f.chat.getChannel(0, ch));
  f.mgr.room = true;
  EXPECT_TRUE(f.chat.sendGroupMessage(T, ch.channel, "me", "text", 4));
  EXPECT_TRUE(f.chat.sendGroupData(ch.channel, nullptr, OUT_PATH_UNKNOWN, 0x100, data, 4));
  EXPECT_EQ(2, f.mgr.sent);
  ASSERT_TRUE(f.chat.getChannel(5, ch));
  EXPECT_FALSE(f.chat.sendGroupMessage(T, ch.channel, "me", "text", 4));
  EXPECT_FALSE(f.chat.sendGroupData(ch.channel, nullptr, OUT_PATH_UNKNOWN, 0x100, data, 4));
  EXPECT_EQ(2, f.mgr.sent);
  ch.channel.secret[15] = 1;
  EXPECT_TRUE(f.chat.sendGroupMessage(T, ch.channel, "me", "text", 4)) << "any key will do, also of a place without a name";
}

// What a radio reads after a cut: each of the two files whole, empty, or with anything in it.
TEST(OwnAdvert, TheLaterRecordCountsAlsoWhenItsTimeIsEarlier) {
  uint8_t a[OWN_ADVERT_RECORD_SIZE], b[OWN_ADVERT_RECORD_SIZE], c[OWN_ADVERT_RECORD_SIZE];
  OwnAdvertTime now;
  const std::string first = now.next(T, a);
  now.take(a);
  EXPECT_EQ(T, now.time);
  const std::string second = now.next(T - 500, b);     // its clock was set back
  now.take(b);
  EXPECT_EQ(T - 500, now.time);
  EXPECT_NE(first, second);
  EXPECT_EQ(first, now.next(T, c)) << "the older one is written over";
  OwnAdvertTime other_way;
  other_way.take(b);
  other_way.take(a);
  EXPECT_EQ(T - 500, other_way.time);
}

TEST(OwnAdvert, ADamagedRecordIsLeftOut) {
  uint8_t a[OWN_ADVERT_RECORD_SIZE], b[OWN_ADVERT_RECORD_SIZE];
  OwnAdvertTime one, two;
  one.next(T, a);
  one.take(a);
  one.next(T + 60, b);
  for (int bit = 0; bit < OWN_ADVERT_RECORD_SIZE * 8; bit++) {
    b[bit / 8] ^= 1 << bit % 8;
    two = one;
    two.take(b);
    EXPECT_EQ(T, two.time) << bit;
    b[bit / 8] ^= 1 << bit % 8;
  }
  for (int fill : {0, 0xFF}) {
    uint8_t blank[OWN_ADVERT_RECORD_SIZE];
    memset(blank, fill, sizeof(blank));
    OwnAdvertTime none;
    none.take(blank);
    EXPECT_EQ(0u, none.number) << fill;
    EXPECT_EQ(0u, none.time) << fill;
  }
}

struct ClockAtStart : Fixture, ::testing::Test {
  const uint32_t build = rtcBuildDayEpoch(__DATE__);
  uint32_t start(uint32_t clock, uint32_t stamp, uint32_t own_advert = 0) {
    if (stamp) {
      ContactInfo c = contact();
      memset(c.id.pub_key, 0x31, PUB_KEY_SIZE);
      c.lastmod = stamp;
      EXPECT_TRUE(chat.addContact(c));
    }
    rtc.stands = true;
    rtc.now = clock;
    chat.bootstrapRTCfromContacts(own_advert);
    return rtc.now;
  }
};

TEST_F(ClockAtStart, ARightClockStays) { EXPECT_EQ(build + 7200, start(build + 7200, build + 3600)); }
TEST_F(ClockAtStart, AnUnsetClockGoesToTheNewestStamp) { EXPECT_EQ(build + 3601, start(1715770351, build + 3600)); }
TEST_F(ClockAtStart, AClockAtTheStampGoesPastIt) { EXPECT_EQ(build + 3601, start(build + 3600, build + 3600)); }
TEST_F(ClockAtStart, AClockThatCannotBeThePresentIsSetBack) { EXPECT_EQ(build + 3601, start(3226452825UL, build + 3600)); }
TEST_F(ClockAtStart, AnOwnAdvertLaterThanEveryContactCounts) { EXPECT_EQ(build + 9001, start(1715770351, build + 3600, build + 9000)); }
TEST_F(ClockAtStart, AnOwnAdvertWithoutAnyContactCounts) { EXPECT_EQ(build + 9001, start(1715770351, 0, build + 9000)); }
TEST_F(ClockAtStart, AnOlderOwnAdvertChangesNothing) { EXPECT_EQ(build + 3601, start(1715770351, build + 3600, build + 9)); }
TEST_F(ClockAtStart, ARightClockIsNotSetBackToTheOwnAdvert) { EXPECT_EQ(build + 9500, start(build + 9500, 0, build + 9000)); }
TEST_F(ClockAtStart, AnOwnAdvertThatCannotBeATimeIsNotFollowed) {
  EXPECT_EQ(1715770351u, start(1715770351, 0, 3226452825UL));
  EXPECT_EQ(1715770351u, start(1715770351, 0, RTC_BACKUP_TIME_MIN));
}
TEST_F(ClockAtStart, NoContactsNoChange) {
  EXPECT_EQ(1715770351u, start(1715770351, 0));
  EXPECT_EQ(3226452825u, start(3226452825UL, 0));
}

TEST(KeptAdvert, IsWrittenWhenItsContentChangesAndOnceADay) {
  Fixture f;
  Advert a;
  f.hear(T, a);
  EXPECT_EQ(1, f.chat.kept_writes);
  f.hear(T + 600, a);
  f.hear(T + ADVERT_KEPT_SECS - 1, a);
  EXPECT_EQ(1, f.chat.kept_writes);
  f.hear(T + ADVERT_KEPT_SECS, a);
  EXPECT_EQ(2, f.chat.kept_writes) << "a day old";
  a.name = "SE-JKG-Hab2";   // as long as the old one
  f.hear(T + ADVERT_KEPT_SECS + 1, a);
  EXPECT_EQ(3, f.chat.kept_writes) << "name";
}

// The list keeps the last place it was told, so for the list nothing is new. The advert that is
// passed on must not go on telling a place its owner has stopped telling.
TEST(KeptAdvert, APlaceThatIsNoLongerToldIsNotSharedOn) {
  Fixture f;
  Advert a;
  f.hear(T, a);
  a.place = false;
  EXPECT_EQ(TIMES, f.hear(T + 60, a));
  EXPECT_EQ(2, f.chat.kept_writes);
}

TEST(KeptAdvert, AnotherWayHereIsNotAnotherAdvert) {
  Fixture f;
  Advert a;
  a.hops = 2;
  f.hear(T, a);
  a.hops = 4;
  f.hear(T + 60, a);
  a.hops = 1;
  f.hear(T + 120, a);
  EXPECT_EQ(1, f.chat.kept_writes);
}

TEST(KeptAdvert, AnotherSenderAndAnEarlierTimeAreWritten) {
  Fixture f;
  f.hear(T);
  f.hear(T + 60, Advert(), 0x32);   // the file finds its record by seven bytes of the key
  EXPECT_EQ(2, f.chat.kept_writes);
  f.chat.removeContact(*f.chat.lookupContactByPubKey(std::vector<uint8_t>(PUB_KEY_SIZE, 0x32).data(), PUB_KEY_SIZE));
  f.hear(T, Advert(), 0x32);        // removed, and its clock was set back
  EXPECT_EQ(3, f.chat.kept_writes);
}

TEST(KeptAdvert, OnlyTheAdvertThatAddsAContactCountsAsNew) {
  Fixture f;
  Advert a;
  a.hops = 3;
  f.hear(T, a);
  EXPECT_TRUE(f.chat.just_added);
  a.name = "another";
  f.hear(T + 1, a);
  EXPECT_EQ(2, f.chat.kept_writes);
  EXPECT_FALSE(f.chat.just_added);
  f.chat.removeContact(*f.chat.lookupContactByPubKey(&f.chat.kept[advertKeyAt(f.chat.kept.data())], PUB_KEY_SIZE));
  f.hear(T, a);
  EXPECT_TRUE(f.chat.just_added) << "removed and added again";
}

TEST(KeptAdvert, HowOldItMayGetIsTheStoresToSay) {
  Fixture f;
  f.hear(T);
  const std::vector<uint8_t> kept = f.chat.kept;
  f.hear(T + ADVERT_KEPT_SECS);
  const std::vector<uint8_t> heard = f.chat.kept;
  const int n = (int)kept.size();
  EXPECT_FALSE(advertKeptIsGood(kept.data(), n, heard.data(), n));
  EXPECT_TRUE(advertKeptIsGood(kept.data(), n, heard.data(), n, ADVERT_KEPT_SECS + 1));
}

TEST(KeptAdvert, TheTimeOfHalfAnAdvertIsNotRead) {
  Fixture f;
  f.hear(T);
  const int whole = advertKeyAt(f.chat.kept.data()) + PUB_KEY_SIZE + 4;
  for (int len = 0; len <= whole; len++) {
    const std::vector<uint8_t> part(f.chat.kept.begin(), f.chat.kept.begin() + len);
    EXPECT_EQ(len == whole ? T : 0, advertTimeOf(part.data(), len)) << len;
  }
}

TEST(KeptAdvert, NothingKeptOrHalfARecordIsNotGood) {
  Fixture f;
  f.hear(T);
  const std::vector<uint8_t> heard = f.chat.kept;
  const int n = (int)heard.size();
  EXPECT_TRUE(advertKeptIsGood(heard.data(), n, heard.data(), n));
  for (int len = 0; len < n; len++) {
    const std::vector<uint8_t> part(heard.begin(), heard.begin() + len);   // so that a read past its end is seen
    EXPECT_FALSE(advertKeptIsGood(part.data(), len, heard.data(), n)) << len;
    EXPECT_FALSE(advertKeptIsGood(heard.data(), n, part.data(), len)) << len;
    if (len < 102) EXPECT_FALSE(advertKeptIsGood(part.data(), len, part.data(), len)) << len;
  }
  std::vector<uint8_t> other = heard;
  other[0] ^= 0x40;
  EXPECT_FALSE(advertKeptIsGood(other.data(), n, heard.data(), n)) << "another payload version";
}

// The companion itself is not built here, so its calls are read in its source: the right question
// in the right function, and in the right order. Comments do not count.
namespace {

std::string sourceOf(const char* path) {
  std::string src;
  FILE* f = fopen(path, "r");
  if (f == nullptr) { ADD_FAILURE() << path; return src; }
  char buf[4096];
  while (fgets(buf, sizeof(buf), f)) {
    std::string line = buf;
    const size_t comment = line.find("//");
    if (comment != std::string::npos) line = line.substr(0, comment) + "\n";
    src += line;
  }
  fclose(f);
  return src;
}

// From [from] to the first [to] after it.
std::string part(const std::string& src, const std::string& from, const std::string& to = "\n}") {
  const size_t a = src.find(from);
  const size_t b = a == std::string::npos ? a : src.find(to, a + from.size());
  if (b == std::string::npos) { ADD_FAILURE() << from << " ... " << to; return ""; }
  return src.substr(a, b - a);
}

bool inOrder(const std::string& text, std::vector<std::string> calls) {
  size_t at = 0;
  for (const auto& c : calls) {
    at = text.find(c, at);
    if (at == std::string::npos) return false;
    at += c.size();
  }
  return true;
}

const char* MESH = "examples/companion_radio/MyMesh.cpp";
const std::string SOON_LINE = "dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);";

}  // namespace

TEST(CompanionSource, AnAdvertIsComparedWithTheContactBeforeIt) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::onAdvertRecv("),
                      {"\n  _contact_saves.advertComes(lookupContactByPubKey(id.pub_key, PUB_KEY_SIZE));", "\n  BaseChatMesh::onAdvertRecv("}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::onDiscoveredContact("),
                      {"\n  if (!is_new && _contact_saves.advertIsNews(contact, millis())) " + SOON_LINE}));
}

TEST(CompanionSource, AChatMessageMovesTheTimesAlsoFromABlockedSender) {
  EXPECT_TRUE(inOrder(part(sourceOf(MESH), "void MyMesh::onMessageRecv("),
                      {"\n  _contact_saves.timesMoved(millis());", "blocksKey("}));
}

TEST(CompanionSource, TheLoopSavesWhatIsDueAndKeepsWhatFailed) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::loop("),
                      {"\n  if (may_save && _contact_saves.saveNow(millis(), dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry))) {", "\n    saveContacts();"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::saveContacts("),
                      {"\n  bool times_left = false;", "\n  all |= _contact_saves.leftDue(millis());",
                       "\n  const bool ok = _store->saveContacts(this, save_filter, all ? NULL : &times_left);",
                       "\n  _contact_saves.saved(ok, millis(), times_left);", "\n  dirty_contacts_expiry = 0;"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::saveWaitingContacts("),
                      {"\n  if (dirty_contacts_expiry || _contact_saves.waiting()) saveContacts(true);"}));
  const std::string store = part(sourceOf("examples/companion_radio/DataStore.cpp"), "bool DataStore::saveContacts(");
  EXPECT_TRUE(inOrder(store, {"#if defined(NRF52_PLATFORM)", "\n  return !_unread_contacts && writeContactFiles(", "#else", "if (!file) return false;",
                              "bool ok = write(file);", "file.close();", "if (ok && bytes > 0) {", "ok = file && file.size() == bytes;", "return ok;"}));
}

TEST(CompanionSource, ChannelsThatWereNotSavedAreTriedAgain) {
  const std::string src = sourceOf(MESH);
  EXPECT_NE(std::string::npos, sourceOf("examples/companion_radio/MyMesh.h").find("void saveChannels() { _channel_saves.saved(_store->saveChannels(this), millis()); }"));
  EXPECT_TRUE(inOrder(part(src, "if (setChannel(channel_idx, channel)) {", "} else {"), {"\n      _channel_saves.forget();", "\n      saveChannels();"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::loop("), {"\n  if (may_save && _channel_saves.due(millis())) saveChannels();"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::saveWaitingContacts("), {"\n  if (_channel_saves.any()) saveChannels();"}));
  EXPECT_TRUE(inOrder(part(src, "strcmp(cli_command, \"erase\")", "} else {"), {"if (success) {", "\n        forgetChannels();"}));
}

// helpers/SosButton.h, SosButtonUse: a save in the middle of the alarm gesture could end in a power-off.
TEST(CompanionSource, SavesThatStartOnTheirOwnWaitForTheAlarmButton) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::loop("),
                      {"const bool may_save = !lou_sos_button_use.busy(millis());", "\n  if (may_save && _waiting_save.saveNow(",
                       "\n  if (may_save && _contact_saves.saveNow(", "\n  if (may_save && _channel_saves.due(", "\n  autoScopeLoop(may_save);"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::autoScopeLoop("), {"\n  if (may_save && regionSaveNow(", "\n    savePrefs();"}));
  for (const char* screen : {"src/helpers/ui/companion-new/UITask.cpp", "src/helpers/ui/companion-tiny/UITask.cpp"}) {
    EXPECT_TRUE(inOrder(part(sourceOf(screen), "bool UITask::sosButton("),
                        {"\n  lou_sos_button_use.seen(millis(), pressed && ", "button.update("})) << screen;
  }
  const std::string orig = part(sourceOf("src/helpers/ui/companion-orig/UITask.cpp"), "void UITask::loop(");
  EXPECT_TRUE(inOrder(orig, {"\n      lou_sos_button_use.seen(millis(), _node_prefs->lou_sos_button && _userButton->isPressedNow());", "sosButton(_sos_btn,",
                             "\n      lou_sos_button_use.seen(millis(), _node_prefs->lou_sos_button && _userButtonAnalog->isPressedNow());", "sosButton(_sos_btn_ana,"}));
}

// Back from stock MeshCore the settings are saved during the start, before begin() gives the sensors their
// place: savePrefs() would write 0, 0 over the saved one, and the second copy would follow.
TEST(CompanionSource, APlaceIsNotLostWhenLousSettingsComeBack) {
  EXPECT_TRUE(inOrder(part(sourceOf(MESH), "void MyMesh::keepPrefsInTwoCopies("),
                      {"_prefs.takeLouSettingsFrom(*copy);", "\n        sensors.node_lat = _prefs.node_lat;",
                       "\n        sensors.node_lon = _prefs.node_lon;", "\n        savePrefs();"}));
}

TEST(OwnAdvert, IsToldBeforeAnybodyGetsIt) {
  Fixture f;
  f.rtc.now = T;
  f.rtc.stands = true;
  EXPECT_EQ(nullptr, f.chat.createSelfAdvert("me")) << "no packet free";
  EXPECT_TRUE(f.chat.own.empty());
  f.mgr.room = true;
  ASSERT_NE(nullptr, f.chat.createSelfAdvert("me"));
  f.rtc.now = T + 5;
  ASSERT_NE(nullptr, f.chat.createSelfAdvert("me", 57.9, 14.07));
  EXPECT_EQ((std::vector<uint32_t>{T, T + 5}), f.chat.own);
  EXPECT_EQ(0, f.mgr.sent);
}

TEST(CompanionSource, TheTimeOfAnOwnAdvertIsKept) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::onSelfAdvert("), {"memcpy(&stamp, &advert->payload[PUB_KEY_SIZE], 4);", "\n  _store->saveAdvertTime(stamp);"}));
  EXPECT_NE(std::string::npos, sourceOf("examples/companion_radio/MyMesh.h").find("void onSelfAdvert(const mesh::Packet* advert) override;"));
  EXPECT_EQ(std::string::npos, src.find("createAdvert(")) << "an advert made past createSelfAdvert() is not kept";
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::begin("), {"loadContacts(this)", "\n  bootstrapRTCfromContacts(_store->loadAdvertTime());"}));
  EXPECT_TRUE(inOrder(part(src, "strcmp(cli_command, \"rebuild\")", "} else {"),
                      {"own_advert = _store->loadAdvertTime();", "formatFileSystem()", "saveMainIdentity(self_id)", "\n        if (own_advert) _store->saveAdvertTime(own_advert);"}));
}

TEST(CompanionSource, ErasedChannelsAreForgotten) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::forgetChannels("), {"\n  resetChannels();", "\n  addChannel(\"Public\", PUBLIC_GROUP_PSK);", "\n  _channel_saves.forget();"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::begin("), {"\n  addChannel(\"Public\", PUBLIC_GROUP_PSK);", "loadChannels(this)"})) << "what a new radio knows";
  EXPECT_TRUE(inOrder(part(src, "memcmp(cli_command, \"rm \"", "Failed to remove"),
                      {"if(removed){", "\n          if (channelsFileRemoved(path, is_fs2, _store->getSecondaryFS() != nullptr)) forgetChannels();"}));
}

TEST(CompanionSource, OnlyARealChangeKeepsTheRadioAwake) {
  EXPECT_TRUE(inOrder(part(sourceOf(MESH), "bool MyMesh::hasPendingWork("),
                      {"return _mgr->getOutboundTotal() > 0 || (dirty_contacts_expiry != 0 && !_contact_saves.holdsBack());"}));
}

TEST(CompanionSource, ATimeThatOthersWereToldIsSavedSoon) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::saveContactTimesSoon("),
                      {"\n  if (_contact_saves.timesWait() && !dirty_contacts_expiry) " + SOON_LINE}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::logTx("),
                      {"\n  if (packet->getPayloadType() == PAYLOAD_TYPE_ADVERT && self_id.matches(packet->payload)) saveContactTimesSoon();"}));
  EXPECT_TRUE(inOrder(part(src, "out_frame[0] = RESP_CODE_END_OF_CONTACTS;", "\n    }"), {"\n      saveContactTimesSoon();"}));
}

TEST(CompanionSource, WhatIsChangedOrLearnedIsSavedSoon) {
  const std::string src = sourceOf(MESH);
  const std::string soon = "\n  " + SOON_LINE;
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::onContactPathUpdated("), {soon})) << "a learned way";
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::onSignedMessageRecv("), {soon, "blocksKey("})) << "how far a room is read";
  EXPECT_TRUE(inOrder(part(src, "cmd_frame[0] == CMD_RESET_PATH", "} else {"), {"\n      " + SOON_LINE}));
  EXPECT_TRUE(inOrder(part(src, "cmd_frame[0] == CMD_ADD_UPDATE_CONTACT", "} else if (cmd_frame[0]"),
                      {"updateContactFromFrame(*recipient,", "\n      " + SOON_LINE, "if (addContact(contact)) {", "\n        " + SOON_LINE}));
  EXPECT_TRUE(inOrder(part(src, "cmd_frame[0] == CMD_REMOVE_CONTACT", "} else {"), {"removeContact(*recipient)", "\n      " + SOON_LINE}));
}

TEST(CompanionSource, AnErasedListIsForgotten) {
  const std::string src = sourceOf(MESH);
  EXPECT_TRUE(inOrder(part(src, "strcmp(cli_command, \"erase\")", "} else {"), {"if (success) {", "\n        forgetContacts();"}));
  EXPECT_TRUE(inOrder(part(src, "memcmp(cli_command, \"rm \"", "Failed to remove"),
                      {"\n        if (strchr(path, '.') && contactsFileRemoved(path, is_fs2, _store->getSecondaryFS() != nullptr)) saveWaitingContacts();", "removeFile(",
                       "if(removed){", "\n          if (contactsFileRemoved(path, is_fs2, _store->getSecondaryFS() != nullptr)) {", "\n            forgetContacts();",
                       "\n            if (strchr(path, '.')) _store->loadContacts(this);", "\n            else _store->removeContactParts();"}));
  EXPECT_TRUE(inOrder(part(src, "void MyMesh::forgetContacts("),
                      {"\n  resetContacts();", "\n  _iter_started = false;", "\n  dirty_contacts_expiry = 0;", "\n  _contact_saves.forget();"}));
}

// Every restart and power-off in the companion, also one that is added later: the save stands
// before it in the same branch. Only the factory reset has nothing left to save.
TEST(CompanionSource, TheListIsSavedBeforeEveryRestartAndPowerOff) {
  const std::string src = sourceOf(MESH);
  int found = 0;
  for (const std::string off : {"board.reboot();", "board.powerOff();", "esp_restart();"}) {
    for (size_t at = src.find(off); at != std::string::npos; at = src.find(off, at + 1)) {
      const size_t line = src.rfind('\n', at) + 1;
      const std::string indent = src.substr(line, at - line);
      ASSERT_EQ(std::string::npos, indent.find_first_not_of(' ')) << indent;
      size_t open = line;                      // back to the first line that is indented less
      while (open > 0) {
        const size_t prev = src.rfind('\n', open - 2) + 1;
        const std::string text = src.substr(prev, open - prev - 1);
        const size_t first = text.find_first_not_of(' ');
        open = prev;
        if (first != std::string::npos && text[first] != '#' && first < indent.size()) break;
      }
      const std::string before = src.substr(open, line - open);
      if (before.find("if (success)") != std::string::npos) continue;   // the factory reset
      EXPECT_NE(std::string::npos, before.find("\n" + indent + "saveWaitingContacts();")) << before << off;
      found++;
    }
  }
  EXPECT_EQ(6, found);
  EXPECT_TRUE(inOrder(part(src, "lou_before_power_off = []() {", "};"), {"saveWaitingMessages();", "saveWaitingContacts();"}));
}

TEST(NewKey, TheContactsStayAndGetNewSecrets) {
  Fixture f;
  f.hear(T, Advert(), 0x31);
  f.hear(T, Advert(), 0x32);
  ContactInfo anon = contact();
  anon.type = ADV_TYPE_NONE;
  memset(anon.id.pub_key, 0x33, PUB_KEY_SIZE);
  ASSERT_TRUE(f.chat.addContact(anon));
  const auto secret = [&](uint8_t key) {
    const ContactInfo* c = f.chat.lookupContactByPubKey(std::vector<uint8_t>(PUB_KEY_SIZE, key).data(), PUB_KEY_SIZE);
    return c ? c->getSharedSecret(f.chat.self_id)[0] : -1;
  };
  for (uint8_t key : {0x31, 0x32, 0x33}) EXPECT_EQ(key, secret(key));
  memset(f.chat.self_id.pub_key, 0x44, PUB_KEY_SIZE);
  for (uint8_t key : {0x31, 0x32, 0x33}) EXPECT_EQ(key, secret(key)) << "kept";
  f.chat.forgetSharedSecrets();
  for (uint8_t key : {0x31, 0x32, 0x33}) EXPECT_EQ(key ^ 0x44, secret(key));

  const std::string code = part(sourceOf(MESH), "cmd_frame[0] == CMD_IMPORT_PRIVATE_KEY", "#else");
  EXPECT_TRUE(inOrder(code, {"self_id = identity;", "\n          forgetSharedSecrets();"}));
  EXPECT_EQ(std::string::npos, code.find("resetContacts()"));
  EXPECT_EQ(std::string::npos, code.find("loadContacts("));
}

TEST(CompanionSource, TheScreensAndTheMuziButtonSaveBeforePowerOff) {
  const std::string hook = "if (lou_before_power_off) lou_before_power_off();";
  for (const char* ui : {"src/helpers/ui/companion-new/UITask.cpp", "src/helpers/ui/companion-orig/UITask.cpp",
                         "src/helpers/ui/companion-tiny/UITask.cpp", "variants/heltec_meshpocket_v2/ui-companion/UITask.cpp"}) {
    EXPECT_TRUE(inOrder(part(sourceOf(ui), "void UITask::shutdown("), {"} else {", hook, "_board->powerOff();"})) << ui;
  }
  EXPECT_TRUE(inOrder(part(sourceOf("variants/muzi_base/target.cpp"), "static void muziPowerOff("),
                      {"#ifdef MAX_CONTACTS", hook, "#endif", "board.powerOff();"}));
}

TEST(CompanionSource, AKeptAdvertThatIsGoodIsNotWrittenAgain) {
  EXPECT_TRUE(inOrder(part(sourceOf("examples/companion_radio/MyMesh.h"), "bool putBlobByKey(", "\n  }"),
                      {"\n    if (advertKeptIsGood(kept, getBlobByKey(key, key_len, kept), src_buf, len, _store->advertKeptSecs())) return true;",
                       "lookupContactByPubKey(key, PUB_KEY_SIZE);",
                       "return _store->putBlobByKey(key, key_len, src_buf, len, c && c->last_advert_timestamp == advertTimeOf(src_buf, len));"}));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
