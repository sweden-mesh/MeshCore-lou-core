// The companion's contacts in files of 50 (helpers/ContactFiles.h), saved and loaded by its own DataStore.
// With the core's real littlefs: planning/firmware/nrf52-storage/contacts-files-sim.
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <vector>

#define NRF52_PLATFORM
#define QSPIFLASH 1     // a second file system
#include "../../examples/companion_radio/DataStore.cpp"
#include "helpers/AdvertDataHelpers.h"

// What DataStore.cpp calls beside the contacts, and nothing here uses.
bool IdentityStore::load(const char*, mesh::LocalIdentity&) { return false; }
bool IdentityStore::save(const char*, const mesh::LocalIdentity&) { return false; }
namespace mesh { Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); } }
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) { return false; }
bool CommonRadioPrefs::setByKey(const char*, const char*) { return false; }
bool CommonRadioPrefs::handleCommand(const char*, uint32_t, char*) { return false; }

namespace {

const int MOST = 350, PASSERS_BY = 8;
const uint32_t STAMP = rtcBuildDayEpoch(__DATE__) + 60;

ContactInfo contact(int id, int version = 0) {
  ContactInfo c;
  memset((void*)&c, 0, sizeof(c));
  for (int i = 0; i < PUB_KEY_SIZE; i++) c.id.pub_key[i] = id * 7 + i;
  memcpy(c.id.pub_key, &id, 4);
  snprintf(c.name, sizeof(c.name), "contact %d", id);
  c.type = ADV_TYPE_CHAT + id % 4;
  c.flags = version;
  c.out_path_len = version % 3;
  memset(c.out_path, id + version, sizeof(c.out_path));
  c.last_advert_timestamp = 1700000000 + version;
  c.lastmod = STAMP + version;
  c.gps_lat = id * 11;
  c.gps_lon = -id - version;
  c.sync_since = id ^ version;
  return c;
}
int idOf(const ContactInfo& c) { int id; memcpy(&id, c.id.pub_key, 4); return id; }

// As MeshCore itself writes them: the fields one after the other.
std::string records(const std::vector<ContactInfo>& list) {
  std::string s;
  const uint8_t unused = 0;
  for (const auto& c : list) {
    s.append((const char*)c.id.pub_key, 32).append(c.name, 32).append(1, c.type).append(1, c.flags).append(1, unused);
    s.append((const char*)&c.sync_since, 4).append(1, c.out_path_len).append((const char*)&c.last_advert_timestamp, 4);
    s.append((const char*)c.out_path, 64).append((const char*)&c.lastmod, 4).append((const char*)&c.gps_lat, 4).append((const char*)&c.gps_lon, 4);
  }
  return s;
}

typedef std::map<int, int> Versions;

class Radio : public DataStoreHost {
public:
  std::vector<ContactInfo> list;
  int most = MOST;
  bool onContactLoaded(const ContactInfo& c) override {
    if ((int)list.size() >= most) return false;
    list.push_back(c);
    return true;
  }
  bool hasContact(const uint8_t* key) override {
    for (const auto& c : list) if (memcmp(c.id.pub_key, key, PUB_KEY_SIZE) == 0) return true;
    return false;
  }
  bool getContactForSave(uint32_t i, ContactInfo& c) override {
    if (i >= PASSERS_BY + list.size()) return false;
    if (i < PASSERS_BY) c = contact(90000 + i); else c = list[i - PASSERS_BY];
    if (i < PASSERS_BY) c.type = ADV_TYPE_NONE;
    return true;
  }
  std::vector<ChannelDetails> channels;
  bool onChannelLoaded(uint8_t, const ChannelDetails& ch) override { channels.push_back(ch); return true; }
  bool getChannelForSave(uint8_t i, ChannelDetails& ch) override { if (i >= channels.size()) return false; ch = channels[i]; return true; }

  void add(int from, int to, int version = 0) { for (int i = from; i < to; i++) list.push_back(contact(i, version)); }
  void change(int id, int version) { for (auto& c : list) if (idOf(c) == id) c = contact(id, version); }
  ContactInfo& at(int id) { for (auto& c : list) if (idOf(c) == id) return c; ADD_FAILURE() << id; return list[0]; }
  void hear(int id, uint32_t after) { at(id).lastmod = STAMP + after; at(id).last_advert_timestamp += after; }     // only times
  void remove(int id) { for (size_t i = 0; i < list.size(); i++) if (idOf(list[i]) == id) { list.erase(list.begin() + i); return; } }
  Versions versions() const {
    Versions v;
    for (const auto& c : list) {
      EXPECT_EQ(0u, v.count(idOf(c))) << "twice: " << idOf(c);
      v[idOf(c)] = c.flags;
      EXPECT_EQ(records({contact(idOf(c), c.flags)}), records({c})) << idOf(c);
    }
    return v;
  }
};

class RTC : public mesh::RTCClock {
public:
  uint32_t now = STAMP;
  uint32_t getCurrentTime() override { return now; }
  void setCurrentTime(uint32_t) override {}
} rtc;

bool wanted(const ContactInfo& c) { return c.type != ADV_TYPE_NONE; }

std::string nameOf(int n) { char name[16]; return contactFileName(n, name); }

struct Storage {
  Adafruit_LittleFS inner, fs;
  DataStore store{inner, fs, rtc};
  Storage() { _ContactsChannelsTotalBlocks = 10000; }     // begin() sets it

  bool save(Radio& r) { return store.saveContacts(&r, wanted); }
  bool saveSome(Radio& r, bool& left) { return store.saveContacts(&r, wanted, &left); }
  uint32_t newest() {
    uint32_t most = 0;
    for (const auto& c : load().list) if (rtcStampTellsTheTime(c.lastmod, rtcBuildDayEpoch(__DATE__)) && c.lastmod > most) most = c.lastmod;
    return most;
  }
  Radio load(int most = MOST) { Radio r; r.most = most; store.loadContacts(&r); return r; }
  int in(int n) { return fs.exists(nameOf(n).c_str()) ? (int)(fs.files[nameOf(n)].size() / CONTACT_RECORD_SIZE) : -1; }
  void put(int n, const Radio& r) { fs.files[nameOf(n)] = records(r.list); }
  int writes() { int n = 0; for (auto& w : fs.written) n += w.second; fs.written.clear(); return n; }
};

// Each contact of both lists is there, in one of its two versions, and nothing else.
void isBetween(const Versions& got, const Versions& before, const Versions& now, const std::string& where) {
  for (const auto& g : got) {
    const auto b = before.find(g.first), n = now.find(g.first);
    EXPECT_TRUE((b != before.end() && b->second == g.second) || (n != now.end() && n->second == g.second)) << where << ": " << g.first << " v" << g.second;
  }
  for (const auto& b : before) if (now.count(b.first)) EXPECT_EQ(1u, got.count(b.first)) << where << ": lost " << b.first;
}

// The power goes at every step of the save, then at every step of the save that repairs it.
int cutEverywhere(const Storage& at, const Radio& now, const std::string& what) {
  Storage first;
  first.fs.files = at.fs.files;
  const Versions before = first.load().versions(), after = now.versions();
  int cuts = 0;
  for (int cut = 1;; cut++) {
    Storage s;
    Radio r = now;
    s.fs.files = at.fs.files;
    s.fs.cut_at = cut;
    try { EXPECT_TRUE(s.save(r)); break; } catch (PowerCut&) {}
    cuts++;
    const std::string where = what + ", cut " + std::to_string(cut);
    const Versions left = s.load().versions();
    isBetween(left, before, after, where);
    for (int again = 1;; again++) {
      Storage t;
      Radio q = now;
      t.fs.files = s.fs.files;
      t.fs.cut_at = again;
      bool whole = false;
      try { EXPECT_TRUE(t.save(q)); whole = true; } catch (PowerCut&) {}
      const Versions got = t.load().versions();
      if (whole) { EXPECT_EQ(after, got) << where; break; }
      isBetween(got, left, after, where + " and " + std::to_string(again));
    }
    if (::testing::Test::HasFailure()) break;
  }
  return cuts;
}

}  // namespace

TEST(Files, HoldFiftyEach) {
  for (int n : {0, 1, 49, 50, 51, 99, 100, 101, 350}) {
    Storage s;
    Radio r;
    r.add(0, n);
    ASSERT_TRUE(s.save(r)) << n;
    EXPECT_EQ(r.versions(), s.load().versions()) << n;
    for (int f = 0; f < CONTACT_FILES; f++) {
      const int rest = n - f * 50;
      EXPECT_EQ(rest > 50 ? 50 : rest > 0 ? rest : f ? -1 : 0, s.in(f)) << n << " contacts, file " << f;
    }
    EXPECT_EQ(0, s.fs.opened);
  }
}

TEST(Files, AreWhatMeshCoreWrites) {
  Storage s;
  Radio r;
  r.add(0, 50, 3);
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(records(r.list), s.fs.files["/contacts3"]) << "older firmware reads it";
  r.add(50, 60);
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(records({r.list.begin() + 50, r.list.end()}), s.fs.files["/contacts3.1"]);
}

TEST(Files, NothingNewIsNotWritten) {
  Storage s;
  Radio r;
  r.add(0, 350);
  ASSERT_TRUE(s.save(r));
  s.writes();
  const int step = s.fs.step;
  Radio again = s.load();
  EXPECT_TRUE(s.save(again));
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(step, s.fs.step);
}

TEST(Files, AChangeWritesItsFileOnly) {
  for (int id : {0, 49, 50, 199, 349}) {
    Storage s;
    Radio r;
    r.add(0, 350);
    ASSERT_TRUE(s.save(r));
    s.writes();
    r.change(id, 1);
    ASSERT_TRUE(s.save(r));
    EXPECT_EQ(1, s.fs.written[nameOf(id / 50)]) << id;
    EXPECT_EQ(1, s.writes()) << id;
    EXPECT_EQ(r.versions(), s.load().versions());
  }
}

TEST(Files, ARemovedContactLeavesTheOthersWhereTheyAre) {
  for (int id : {0, 49, 50, 175, 349}) {
    Storage s;
    Radio r;
    r.add(0, 350);
    ASSERT_TRUE(s.save(r));
    s.writes();
    r.remove(id);
    ASSERT_TRUE(s.save(r));
    EXPECT_EQ(1, s.writes()) << id;
    EXPECT_EQ(49, s.in(id / 50));
    EXPECT_EQ(r.versions(), s.load().versions());
    r.add(1000, 1001);
    ASSERT_TRUE(s.save(r));
    EXPECT_EQ(50, s.in(id / 50)) << "the new one takes the place";
    EXPECT_EQ(1, s.writes());
    EXPECT_EQ(r.versions(), s.load().versions());
  }
}

TEST(Files, AnEmptyOneIsRemovedButNotTheFirst) {
  Storage s;
  Radio r;
  r.add(0, 51);
  ASSERT_TRUE(s.save(r));
  r.remove(50);
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(-1, s.in(1));
  EXPECT_EQ(50, s.in(0));
  r.list.clear();
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(0, s.in(0));
  EXPECT_TRUE(s.load().list.empty());
}

TEST(Files, PassersByAreNotSaved) {
  Storage s;
  Radio r;
  r.add(0, 3);
  r.list[1].type = ADV_TYPE_NONE;
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(2, s.in(0));
}

TEST(OldList, IsSplitFromItsEnd) {
  for (int n : {50, 51, 53, 100, 101, 103, 240, 245, 350}) {
    Storage s;
    Radio r;
    r.add(0, n);
    s.put(0, r);
    EXPECT_EQ(r.versions(), s.load().versions());
    s.fs.size(4 + s.fs.used() + 80);     // room for one file beside it, not for all of them
    r.change(n - 1, 1);
    r.change(0, 1);
    ASSERT_TRUE(s.save(r)) << n;
    EXPECT_EQ(r.versions(), s.load().versions()) << n;
    for (int f = 0; f < CONTACT_FILES; f++) EXPECT_LE(s.in(f), 50) << n;
  }
}

TEST(OldList, IsNeverCutWhereLittlefsWouldDamageIt) {
  EXPECT_TRUE(endsABlock(128, 53 * CONTACT_RECORD_SIZE)) << "why it is not cut anywhere else";
  for (uint32_t block : {128, 256, 512, 4096}) {
    for (int k = 1; k < 14; k++) EXPECT_FALSE(endsABlock(block, k * CONTACTS_PER_FILE * CONTACT_RECORD_SIZE)) << block << " " << k;
  }
}

TEST(OldList, WithHalfARecordAtItsEnd) {
  for (int n : {0, 10, 50, 120}) {
    Storage s;
    Radio r;
    r.add(0, n);
    s.put(0, r);
    s.fs.files["/contacts3"].append(100, 'x');
    EXPECT_EQ(r.versions(), s.load().versions());
    ASSERT_TRUE(s.save(r)) << n;
    EXPECT_EQ(0u, s.fs.files["/contacts3"].size() % CONTACT_RECORD_SIZE);
    EXPECT_EQ(r.versions(), s.load().versions());
  }
}

TEST(TwoFiles, TheLowerOneHasTheNewerContact) {
  Storage s;
  Radio low, high;
  low.add(0, 10, 2);
  high.add(5, 20, 1);
  s.put(0, low);
  s.put(3, high);
  Radio r = s.load();
  Versions want = low.versions();
  for (int i = 10; i < 20; i++) want[i] = 1;
  EXPECT_EQ(want, r.versions());
  EXPECT_GT(cutEverywhere(s, r, "nothing changed"), 0);
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(10, s.in(3));
  EXPECT_EQ(want, s.load().versions());
}

TEST(TwoFiles, ARemovedContactGoesFromBoth) {
  Storage s;
  Radio low, high;
  low.add(0, 10, 2);
  high.add(5, 20, 1);
  s.put(0, low);
  s.put(1, high);
  Radio r = s.load();
  r.remove(7);
  cutEverywhere(s, r, "removed");
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(0u, s.load().versions().count(7));
}

TEST(OlderFirmware, ItsListAndTheOtherFilesAreOneAgain) {
  Storage s;
  Radio r;
  r.add(0, 200);
  ASSERT_TRUE(s.save(r));
  Radio old;
  old.add(0, 50);           // all it sees
  old.remove(3);
  old.change(4, 9);
  old.add(120, 121, 5);     // heard anew
  old.add(500, 540);
  s.put(0, old);
  Versions want = r.versions();
  want.erase(3);
  want[4] = 9;
  want[120] = 5;
  for (int i = 500; i < 540; i++) want[i] = 0;
  Radio back = s.load();
  EXPECT_EQ(want, back.versions());
  cutEverywhere(s, back, "back");
  back.remove(120);
  want.erase(120);
  cutEverywhere(s, back, "back, and the one in two files removed");
  ASSERT_TRUE(s.save(back));
  EXPECT_EQ(want, s.load().versions());
}

TEST(OlderFirmware, MoreThanTheListHolds) {
  Storage s;
  Radio r;
  r.add(0, 350);
  ASSERT_TRUE(s.save(r));
  Radio old;
  old.add(1000, 1150);
  s.put(0, old);
  s.fs.size(2000);
  Radio back = s.load();
  EXPECT_EQ(350u, back.list.size());
  EXPECT_EQ(1000, idOf(back.list[0])) << "its own come first";
  ASSERT_TRUE(s.save(back));
  EXPECT_EQ(back.versions(), s.load().versions());
}

TEST(PowerCut, LosesNothing) {
  for (int n : {1, 49, 50, 51, 100, 350}) {
    Storage s;
    Radio r;
    r.add(0, n);
    ASSERT_TRUE(s.save(r));
    const std::string what = std::to_string(n) + " contacts, ";
    for (int id : {0, n / 2, n - 1}) {
      Radio now = r;
      now.change(id, 1);
      EXPECT_EQ(1, cutEverywhere(s, now, what + "changed"));
      now = r;
      now.remove(id);
      EXPECT_EQ(1, cutEverywhere(s, now, what + "removed"));
      now.add(2000, n == MOST ? 2001 : 2003);
      now.change(n / 3, 2);
      cutEverywhere(s, now, what + "all at once");
    }
  }
}

TEST(PowerCut, WhileAnOldListIsSplit) {
  for (int n : {53, 100, 103, 245, 350}) {
    Storage s;
    Radio r;
    r.add(0, n);
    s.put(0, r);
    r.remove(n - 1);
    r.remove(1);
    r.change(n - 2, 1);
    r.change(0, 1);
    r.add(3000, 3001);
    EXPECT_GE(cutEverywhere(s, r, std::to_string(n) + " split"), 2 * ((n - 1) / 50)) << n;
  }
}

struct Heard : ::testing::Test {     // 350 contacts, saved; a time is new in every file, the newest in the fourth
  Storage s;
  Radio r;
  bool left = false;
  void SetUp() override {
    r.add(0, 350);
    ASSERT_TRUE(s.save(r));
    s.writes();
    for (int id = 5; id < 350; id += 50) r.hear(id, id == 155 ? 900 : 100 + id);
  }
  static Versions butTimes(Radio q) {
    for (auto& c : q.list) c.lastmod = STAMP + c.flags, c.last_advert_timestamp = 1700000000 + c.flags;
    return q.versions();
  }
  std::string all() { return records(r.list); }
  std::string stored() { return records(s.load().list); }
};

TEST_F(Heard, OnlyTheFileWithTheNewestStampIsWritten) {
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_TRUE(left);
  EXPECT_EQ(1, s.fs.written["/contacts3.3"]);
  EXPECT_EQ(1, s.writes());
  EXPECT_EQ(STAMP + 900, s.newest());
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_TRUE(left) << "they wait still";
  EXPECT_EQ(0, s.writes()) << "nothing later than what stands there";
  r.hear(20, 900);
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_EQ(0, s.writes()) << "as late, not later";
}

TEST_F(Heard, AllAreWrittenWhenAsked) {
  ASSERT_TRUE(s.saveSome(r, left));
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(all(), stored());
  s.writes();
  left = true;
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_FALSE(left);
  EXPECT_EQ(0, s.writes());
}

TEST_F(Heard, NothingIsLeftWhenTheOnlyNewTimesAreWritten) {
  ASSERT_TRUE(s.save(r));
  r.hear(20, 2000);
  left = true;
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_FALSE(left);
  EXPECT_EQ(all(), stored());
}

TEST_F(Heard, ARealChangeWritesItsFileAndTheNewestStamp) {
  r.at(250).out_path_len = 1;     // as a way that is forgotten: with no new stamp
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_TRUE(left);
  EXPECT_EQ(1, s.fs.written["/contacts3.5"]);
  EXPECT_EQ(1, s.fs.written["/contacts3.3"]);
  EXPECT_EQ(2, s.writes());
  EXPECT_EQ(1, s.load().at(250).out_path_len);
  r.hear(251, 1000);
  r.at(251).flags = 1;
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_EQ(1, s.writes()) << "a change with the newest stamp";
  EXPECT_EQ(STAMP + 1000, s.newest());
}

TEST_F(Heard, EachFieldIsAChangeAndOnlyTheTimesAreNot) {
  const std::vector<void (*)(ContactInfo&)> fields = {
    [](ContactInfo& c) { c.name[0] ^= 1; }, [](ContactInfo& c) { c.type ^= 1; }, [](ContactInfo& c) { c.flags = 0; }, [](ContactInfo& c) { c.sync_since = 0; },
    [](ContactInfo& c) { c.out_path_len = 0; }, [](ContactInfo& c) { c.out_path[63] = 0; }, [](ContactInfo& c) { c.gps_lat = 0; }, [](ContactInfo& c) { c.gps_lon = 0; }};
  r.change(10, 1);
  r.hear(155, 900);
  ASSERT_TRUE(s.save(r));
  s.writes();
  r.hear(10, 1);
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_TRUE(left);
  EXPECT_EQ(0, s.writes());
  for (size_t f = 0; f < fields.size(); f++) {
    fields[f](r.at(10));
    ASSERT_TRUE(s.saveSome(r, left));
    EXPECT_EQ(1, s.writes()) << f;
    EXPECT_EQ(records({r.at(10)}), records({s.load().at(10)})) << f;
  }
}

TEST_F(Heard, TheNewestStampIsStoredAlsoWhenItsContactIsRemoved) {
  ASSERT_TRUE(s.saveSome(r, left));
  r.remove(155);
  s.writes();
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_EQ(2, s.writes());
  EXPECT_EQ(STAMP + 405, s.newest());
}

TEST_F(Heard, AStampThatCannotBeATimeIsNotTheNewest) {
  r.at(30).lastmod = 0xF0000000;     // the app gave it
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_EQ(1, s.fs.written["/contacts3.3"]);
  EXPECT_EQ(STAMP + 900, s.newest());
}

TEST_F(Heard, AClockSetBackIsFollowed) {
  ASSERT_TRUE(s.saveSome(r, left));
  for (auto& c : r.list) c.lastmod = STAMP - 1000;
  r.hear(20, 1);
  s.writes();
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_EQ(STAMP + 1, s.newest());
}

TEST_F(Heard, WhatIsLeftIsNotLostToAPowerCut) {
  r.change(250, 1);
  r.remove(60);
  Storage first;
  first.fs.files = s.fs.files;
  ASSERT_TRUE(s.saveSome(r, left));
  const Versions before = butTimes(first.load()), now = butTimes(r);
  EXPECT_EQ(now, butTimes(s.load()));
  for (int cut = 1; cut < 4; cut++) {
    Storage t;
    t.fs.files = first.fs.files;
    t.fs.cut_at = cut;
    EXPECT_THROW(t.saveSome(r, left), PowerCut) << cut;
    Storage u;
    u.fs.files = t.fs.files;
    isBetween(butTimes(u.load()), before, now, std::to_string(cut));
    ASSERT_TRUE(u.saveSome(r, left));
    EXPECT_EQ(now, butTimes(u.load()));
    EXPECT_EQ(s.newest(), u.newest());
  }
}

TEST_F(Heard, AFailureIsNotTakenForLeft) {
  s.fs.size(s.fs.used() + 10);
  EXPECT_FALSE(s.saveSome(r, left));
  s.fs.size(5000);
  EXPECT_TRUE(s.saveSome(r, left));
  EXPECT_TRUE(left);
  EXPECT_EQ(STAMP + 900, s.newest());
}

TEST(OldList, IsSplitThoughOnlyTimesAreNew) {
  Storage s;
  Radio r;
  bool left;
  r.add(0, 120);
  s.put(0, r);
  r.hear(10, 50);
  r.hear(110, 60);
  ASSERT_TRUE(s.saveSome(r, left));
  EXPECT_TRUE(left);
  EXPECT_EQ(50, s.in(0));
  EXPECT_EQ(20, s.in(2));
  EXPECT_EQ(STAMP + 60, s.newest());
  EXPECT_EQ(120u, s.load().list.size());
}

TEST(FailedSave, OnAFullStorageKeepsTheOldFilesAndSaysSo) {
  Storage s;
  Radio r;
  r.add(0, 120);
  ASSERT_TRUE(s.save(r));
  const Versions before = r.versions();
  const auto files = s.fs.files;
  s.fs.size(s.fs.used() + 20);
  r.change(60, 1);
  EXPECT_FALSE(s.save(r));
  EXPECT_EQ(files, s.fs.files);
  r.change(110, 1);     // this file is smaller and has room
  EXPECT_FALSE(s.save(r));
  isBetween(s.load().versions(), before, r.versions(), "full");
  s.fs.size(800);
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(FailedSave, OfASplitLosesNothing) {
  Storage s;
  Radio r;
  r.add(0, 350);
  s.put(0, r);
  for (int room : {0, 10, 40, 63}) {
    s.fs.size(s.fs.used() + room);
    EXPECT_FALSE(s.save(r)) << room;
    EXPECT_EQ(r.versions(), s.load().versions()) << room;
  }
  s.fs.size(800);
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(FailedSave, IsSeenThoughCloseDoesNotTell) {
  for (const char* file : {"/contacts3", "/contacts3.1", "/contacts3.2"}) {
    Storage s;
    Radio r;
    r.add(0, 120);
    ASSERT_TRUE(s.save(r));
    s.fs.deaf = file;
    for (int id : {10, 60, 110}) r.change(id, 1);
    EXPECT_FALSE(s.save(r)) << file << ": as long as before, but not the new one";
    s.fs.deaf = "";
    EXPECT_TRUE(s.save(r));
    Storage t;
    Radio q;
    q.add(0, 120);
    t.put(0, q);
    t.fs.deaf = file;
    EXPECT_FALSE(t.save(q)) << file << ", a split";
    EXPECT_EQ(q.versions(), t.load().versions());
  }
}

TEST(FailedSave, WhenAFileCannotBeOpenedNothingIsWritten) {
  for (int f = 0; f < 3; f++) {
    Storage s;
    Radio r;
    r.add(0, 120);
    ASSERT_TRUE(s.save(r));
    const auto files = s.fs.files;
    s.fs.no_memory_for = nameOf(f);
    r.change(10, 1);
    EXPECT_FALSE(s.save(r)) << f;
    EXPECT_EQ(files, s.fs.files) << f;
  }
}

TEST(FailedSave, AFileThatCouldNotBeReadIsNotTakenForNone) {
  Storage s;
  Radio r;
  r.add(0, 60);
  ASSERT_TRUE(s.save(r));
  for (int id = 20; id < 40; id++) r.remove(id);     // the first file has room for what the second holds
  r.remove(52);
  s.fs.no_memory_once = "/contacts3.1";
  EXPECT_FALSE(s.save(r));
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(r.versions(), s.load().versions());
}

const std::string ADVERTS(100 * 260, 'a');
const uint8_t SHARED[120] = {1, 2, 3, 4, 5, 6, 7, 8};

// The adverts kept for "Share" have 100 places in one file, and each write wears the same page.
struct KeptPlaces : ::testing::Test {
  Storage s;
  const uint32_t secs = s.store.advertKeptSecs();
  void SetUp() override { rtc.now = 1900000000; }
  void TearDown() override { rtc.now = STAMP; }
  bool hear(int sender, bool just_added = false) {     // true: its place in the file has this very advert
    uint8_t advert[120] = {(uint8_t)sender, 1, 2, 3, 4, 5, 6, 7, (uint8_t)++count}, kept[256];
    EXPECT_TRUE(s.store.putBlobByKey(advert, 8, advert, sizeof(advert), just_added));
    return s.store.getBlobByKey(advert, 8, kept) == sizeof(advert) && memcmp(kept, advert, sizeof(advert)) == 0;
  }
  void fill() { for (int i = 0; i < 100; i++) EXPECT_TRUE(hear(i)) << i; }
  int count = 0;
};

TEST_F(KeptPlaces, AFullFileTakesTenThousandWritesAYear) {
  EXPECT_EQ(100 * 365 * 86400ULL / 10000, secs);
}

TEST_F(KeptPlaces, NobodyLosesAPlaceTooSoon) {
  fill();
  const auto files = s.fs.files;
  rtc.now += secs - 1;
  EXPECT_FALSE(hear(100));
  EXPECT_EQ(files, s.fs.files);
  rtc.now++;
  EXPECT_TRUE(hear(100));
  for (int i = 101; i < 200; i++) EXPECT_TRUE(hear(i)) << i;
  EXPECT_FALSE(hear(200)) << "every place is new again";
}

TEST_F(KeptPlaces, AContactJustAddedGetsTheOldestPlaceAtOnce) {
  hear(0);
  rtc.now += 60;
  for (int i = 1; i < 100; i++) hear(i);
  EXPECT_TRUE(hear(100, true));
  uint8_t kept[256], first[8] = {0, 1, 2, 3, 4, 5, 6, 7}, second[8] = {1, 1, 2, 3, 4, 5, 6, 7};
  EXPECT_EQ(0, s.store.getBlobByKey(first, 8, kept));
  EXPECT_EQ(120, s.store.getBlobByKey(second, 8, kept));
}

TEST_F(KeptPlaces, WhoHasAPlaceIsWrittenAlsoTheSameDay) {
  fill();
  EXPECT_TRUE(hear(7)) << "whether its content is new is asked before";
}

TEST_F(KeptPlaces, AClockThatWasAheadDoesNotCloseTheFile) {
  rtc.now += 400 * 86400;
  fill();
  rtc.now -= 400 * 86400;
  for (int i = 100; i < 200; i++) EXPECT_TRUE(hear(i)) << i;
  EXPECT_FALSE(hear(200));
}

// Older firmware heard 120 contacts of the other files anew, and there is no room to clear them out of those.
struct NoRoom : ::testing::Test {
  Storage s;
  Radio now;
  Versions before;
  void SetUp() override {
    Radio r, old;
    r.add(0, 350);
    ASSERT_TRUE(s.save(r));
    old.add(0, 50);
    old.add(100, 220, 1);
    s.put(0, old);
    s.fs.files["/adv_blobs"] = ADVERTS;
    s.fs.size(s.fs.used() + 20);
    now = s.load();
    before = now.versions();
    now.change(7, 3);
  }
};

TEST_F(NoRoom, TheAdvertsMakeRoomAndComeAgain) {
  EXPECT_TRUE(s.save(now));
  EXPECT_EQ(now.versions(), s.load().versions());
  EXPECT_FALSE(s.fs.exists("/adv_blobs"));
  EXPECT_TRUE(s.store.putBlobByKey(SHARED, 8, SHARED, sizeof(SHARED)));
  uint8_t kept[256];
  EXPECT_EQ(sizeof(SHARED), s.store.getBlobByKey(SHARED, 8, kept));
  now.change(8, 3);
  EXPECT_TRUE(s.save(now));
  EXPECT_TRUE(s.fs.exists("/adv_blobs")) << "there is room again";
}

TEST_F(NoRoom, APowerCutAnywhereLosesNoContact) {
  EXPECT_GT(cutEverywhere(s, now, "no room"), 5);
}

TEST_F(NoRoom, OnlyOnceAndThenTheSaveHasFailed) {
  s.fs.files["/other"] = std::string(200 * 120, 'x');
  s.fs.size(s.fs.used() - s.fs.blocks(ADVERTS.size()) + 20);
  EXPECT_FALSE(s.save(now));
  isBetween(s.load().versions(), before, now.versions(), "failed twice");
  EXPECT_FALSE(s.fs.exists("/adv_blobs"));
  EXPECT_FALSE(s.store.putBlobByKey(SHARED, 8, SHARED, sizeof(SHARED)));
  EXPECT_FALSE(s.fs.exists("/adv_blobs")) << "not a short one";
  const auto files = s.fs.files;
  EXPECT_FALSE(s.save(now));
  EXPECT_EQ(files, s.fs.files);
  s.fs.size(3000);
  EXPECT_TRUE(s.save(now));
  EXPECT_EQ(now.versions(), s.load().versions());
}

TEST_F(NoRoom, OtherFailuresLeaveTheAdverts) {
  for (const char* file : {"/contacts3", "/contacts3.2"}) {
    s.fs.no_memory_for = file;
    EXPECT_FALSE(s.save(now)) << file;
    EXPECT_EQ(ADVERTS, s.fs.files["/adv_blobs"]);
  }
  s.fs.no_memory_for = "";
  s.fs.size(3000);
  s.fs.deaf = "/contacts3.4";
  EXPECT_FALSE(s.save(now)) << "there is room, it is something else";
  EXPECT_EQ(ADVERTS, s.fs.files["/adv_blobs"]);
  s.fs.size(s.fs.used());
  _ContactsChannelsTotalBlocks = 5;
  EXPECT_FALSE(s.save(now)) << "a damaged storage: nobody knows how much room there is";
  EXPECT_EQ(ADVERTS, s.fs.files["/adv_blobs"]);
}

TEST_F(NoRoom, NoMemoryToOpenAFileForWritingIsNotWantOfRoom) {
  s.fs.no_memory_to_write = "/contacts3.4";
  EXPECT_FALSE(s.save(now));
  EXPECT_EQ(ADVERTS, s.fs.files["/adv_blobs"]);
}

TEST_F(NoRoom, AFileThatKeptItsOldContentAtCloseIsWantOfRoom) {
  s.fs.size(s.fs.used() + 50);     // the first write goes well, but there is no room for 50
  s.fs.deaf = "/contacts3.4";
  EXPECT_FALSE(s.save(now));
  EXPECT_FALSE(s.fs.exists("/adv_blobs"));
  isBetween(s.load().versions(), before, now.versions(), "deaf");
}

TEST(FailedSave, ACopyThatWasLostAtCloseIsWantOfRoom) {
  Storage s;
  Radio r;
  r.add(0, 60);
  s.put(0, r);
  s.fs.files["/adv_blobs"] = ADVERTS;
  s.fs.size(s.fs.used() + 30);
  s.fs.deaf = "/contacts3.1";
  EXPECT_FALSE(s.save(r));
  EXPECT_FALSE(s.fs.exists("/adv_blobs"));
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(FailedSave, ACopyThatDoesNotFitGetsTheRoomOfTheAdverts) {
  Storage s;
  Radio r;
  r.add(0, 100);
  s.put(0, r);
  s.fs.files["/adv_blobs"] = ADVERTS;
  s.fs.size(s.fs.used() + 10);
  EXPECT_TRUE(s.save(r));
  EXPECT_FALSE(s.fs.exists("/adv_blobs"));
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(FailedSave, RoomIsAskedForOnlyOnce) {
  Storage s;
  Radio r;
  r.add(0, 10);
  s.fs.deaf = "/contacts3";
  int asked = 0;
  bool left;
  EXPECT_FALSE(saveContactFiles(s.fs, FILE_O_READ, FILE_O_WRITE, (int)r.list.size(),
                                [&](int i, ContactInfo& c) { c = r.list[i]; return true; }, &left, [&] { asked++; return true; }));
  EXPECT_EQ(1, asked);
}

TEST(FailedSave, ANewFileThatCannotBeMadeIsWantOfRoom) {
  Storage s;
  Radio r;
  r.add(0, 100);
  ASSERT_TRUE(s.save(r));
  s.fs.files["/adv_blobs"] = ADVERTS;
  s.fs.size(s.fs.used());
  r.add(100, 101);
  s.fs.cannot_make = 1;
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(FailedLoad, WhatCouldNotBeOpenedIsReadBeforeTheNextSave) {
  for (int f = 0; f < 7; f++) {
    Storage s;
    Radio r;
    r.add(0, 350);
    ASSERT_TRUE(s.save(r));
    s.fs.no_memory_for = nameOf(f);
    Radio now = s.load();
    EXPECT_EQ(300u, now.list.size()) << f;
    const int removed = f == 3 ? 10 : 160;
    now.remove(removed);
    r.remove(removed);
    const auto files = s.fs.files;
    EXPECT_FALSE(s.save(now)) << f;
    EXPECT_EQ(files, s.fs.files) << f;
    s.fs.no_memory_for = "";
    EXPECT_TRUE(s.save(now)) << f;
    EXPECT_EQ(r.versions(), now.versions()) << f << ": the list has them too, and not the one that was removed";
    EXPECT_EQ(r.versions(), s.load().versions()) << f;
  }
}

TEST(FailedSave, MoreContactsThanTheFilesHold) {
  Storage s;
  s.fs.size(5000);
  Radio r;
  r.add(0, CONTACT_FILES * CONTACTS_PER_FILE);
  EXPECT_TRUE(s.save(r));
  r.add(5000, 5001);
  EXPECT_FALSE(s.save(r));
}

// The companion's list has as many places as it has room for, used or not, so its file never changes its length.
struct Channels : ::testing::Test {
  Storage s;
  Radio r;
  static ChannelDetails channel(int id) {
    ChannelDetails ch;
    memset((void*)&ch, 0, sizeof(ch));
    snprintf(ch.name, sizeof(ch.name), "channel %d", id);
    memset(ch.channel.secret, id, sizeof(ch.channel.secret));
    return ch;
  }
  static std::string text(const std::vector<ChannelDetails>& list) {
    std::string t;
    for (const auto& ch : list) t.append(ch.name, 32).append((const char*)ch.channel.secret, 32);
    return t;
  }
  std::string stored() { Radio in; s.store.loadChannels(&in); return text(in.channels); }
  void SetUp() override {
    for (int i = 0; i < 40; i++) r.channels.push_back(channel(i));
    ASSERT_TRUE(s.store.saveChannels(&r));
    ASSERT_EQ(text(r.channels), stored());
  }
};

TEST_F(Channels, ASaveThatWasLostAtCloseIsNotTakenForGood) {
  const std::string old = stored();
  for (int part = 0; part < 2; part++) {
    ChannelDetails ch = channel(17);
    if (part == 0) ch.name[0] = 'C'; else ch.channel.secret[31] ^= 1;
    r.channels[17] = ch;
    s.fs.deaf = "/channels2";
    EXPECT_FALSE(s.store.saveChannels(&r)) << part;
    EXPECT_EQ(old, stored()) << "the old list stands";
  }
  s.fs.deaf = "";
  EXPECT_TRUE(s.store.saveChannels(&r));
  EXPECT_EQ(text(r.channels), stored());
}

TEST_F(Channels, WhenTheFileCannotBeOpenedTheSaveHasFailed) {
  r.channels[3] = channel(99);
  s.fs.no_memory_to_write = "/channels2";
  EXPECT_FALSE(s.store.saveChannels(&r));
  s.fs.no_memory_to_write = "";
  s.fs.no_memory_to_read = "/channels2";
  EXPECT_FALSE(s.store.saveChannels(&r)) << "written, and nobody knows how";
  s.fs.no_memory_to_read = "";
  s.fs.unreadable = "/channels2";
  EXPECT_FALSE(s.store.saveChannels(&r)) << "written, and not to be read";
  s.fs.unreadable = "";
  EXPECT_TRUE(s.store.saveChannels(&r));
  EXPECT_EQ(text(r.channels), stored());
}

TEST_F(Channels, OnAFullStorageTheSaveHasFailed) {
  r.channels[3] = channel(99);
  s.fs.size(5);
  EXPECT_FALSE(s.store.saveChannels(&r));
  s.fs.size(800);
  EXPECT_TRUE(s.store.saveChannels(&r));
}

TEST_F(Channels, AFileThatIsLongerOrShorterThanTheListIsNotIt) {
  s.fs.deaf = "/channels2";
  r.channels.pop_back();
  EXPECT_FALSE(s.store.saveChannels(&r));
  r.channels.push_back(channel(39));
  EXPECT_TRUE(s.store.saveChannels(&r)) << "the same as before";
  r.channels.push_back(channel(40));
  EXPECT_FALSE(s.store.saveChannels(&r));
  EXPECT_EQ(0, s.fs.opened);
}

TEST(DamagedFile, IsWrittenAnew) {
  Storage s;
  Radio r;
  r.add(0, 120);
  ASSERT_TRUE(s.save(r));
  s.writes();
  s.fs.files["/contacts3.1"].resize(1000);
  s.fs.files["/contacts3.2"][70] ^= 1;
  s.fs.files["/contacts3.2"][CONTACT_RECORD_SIZE + 5] ^= 1;     // another key
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(2, s.writes());
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(DamagedFile, ThatEndsInAReadErrorGivesWhatStandsBeforeIt) {
  Storage s;
  Radio r;
  r.add(0, 120);
  ASSERT_TRUE(s.save(r));
  s.fs.unreadable = "/contacts3.1";
  s.fs.unreadable_at = 20 * CONTACT_RECORD_SIZE;
  EXPECT_EQ(90u, s.load().list.size());
  EXPECT_FALSE(s.save(r)) << "still not readable";
  s.fs.unreadable = "";
  EXPECT_TRUE(s.save(r));
  EXPECT_EQ(r.versions(), s.load().versions());
}

TEST(RemovedOnTheConsole, TheFirstFileTakesTheOthersWithIt) {
  Storage s;
  Radio r;
  r.add(0, 350);
  ASSERT_TRUE(s.save(r));
  s.fs.files["/channels2"] = "x";
  ASSERT_TRUE(s.store.removeFile(&s.fs, "/contacts3"));
  s.store.removeContactParts();
  EXPECT_TRUE(s.load().list.empty());
  EXPECT_EQ(1u, s.fs.files.size());
}

TEST(Memory, IsGivenBackAndTwoFilesAreOpenAtMost) {
  Storage s;
  Radio r;
  r.add(0, 350);
  s.put(0, r);
  ASSERT_TRUE(s.save(r));
  EXPECT_EQ(0, s.fs.opened);
  EXPECT_LE(s.fs.most_open, 2);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
