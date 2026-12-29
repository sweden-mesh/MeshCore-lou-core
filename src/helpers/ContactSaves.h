#pragma once
#include <stdint.h>
#include <string.h>
#include "AdvertDataHelpers.h"
#include "ContactInfo.h"
#include "WaitingMessages.h"

// When an advert from a saved contact is worth a write (lou-26). Pure; pinned by
// test/test_contact_saves.
//
// MeshCore writes the whole contact list 5 s after every advert, and the advert itself to its own
// file. Most adverts say what the last one said, with a new time. On an nRF52 each of the two
// writes erases 6 to 15 flash pages and stops the program for half a second or more.

// A list where only times are new is written at most this long after the first of them.
#define CONTACT_TIMES_SAVE_MINUTES   60

// Where the list is in several files (ContactFiles.h) that save and those for a real change leave files in which only times are new.
// They are written before a restart or a power-off, and else this long after the first was left: with the hour, a day.
#define CONTACT_LEFT_TIMES_HOURS     23

// A save that failed is tried again after a minute, then after 2, 4, 8 and at most 16: on a full
// flash each try wears it as much as a save that worked. A change made since then waits at most 4.
#define CONTACT_RETRY_MILLIS         60000UL
#define CONTACT_RETRY_DOUBLINGS      4
#define CONTACT_CHANGED_DOUBLINGS    2

// [before]: the contact as it was when the advert came, of type ADV_TYPE_NONE when it was not a
// saved contact. True when the advert brought nothing but new times. Also asked of a contact in a
// file and the same in the list; how far a room is read (sync_since) no advert changes.
static inline bool contactOnlyTimesNew(const ContactInfo& before, const ContactInfo& now) {
  return before.type != ADV_TYPE_NONE && before.type == now.type && before.flags == now.flags &&
         strncmp(before.name, now.name, sizeof(before.name)) == 0 &&
         before.gps_lat == now.gps_lat && before.gps_lon == now.gps_lon &&
         before.out_path_len == now.out_path_len && before.sync_since == now.sync_since &&
         memcmp(before.out_path, now.out_path, sizeof(before.out_path)) == 0;
}

class FailedSaves {
  uint8_t _in_a_row = 0;
  uint32_t _last_at = 0;
public:
  bool any() const { return _in_a_row > 0; }
  // Is it time to try again? [changed]: there is something new to save since the last try.
  bool due(uint32_t now_ms, bool changed = false) const {
    if (!any()) return false;
    const uint8_t doublings = changed && _in_a_row > CONTACT_CHANGED_DOUBLINGS ? CONTACT_CHANGED_DOUBLINGS : _in_a_row - 1;
    return (uint32_t)(now_ms - _last_at) >= CONTACT_RETRY_MILLIS << doublings;
  }
  void saved(bool ok, uint32_t now_ms) {
    if (ok) { _in_a_row = 0; return; }
    if (_in_a_row <= CONTACT_RETRY_DOUBLINGS) _in_a_row++;
    _last_at = now_ms;
  }
  void forget() { _in_a_row = 0; }
};

// What of the contact list waits to be written, beside MeshCore's own 5 s for a real change.
class ContactSaves {
  ContactInfo _before;
  WaitingLazySave _times;    // the first change starts the hour: later ones would put it off for ever
  FailedSaves _failed;       // while there are any, the whole list waits
  bool _left = false;        // files with new times were left, the first of them at _left_at
  uint32_t _left_at = 0;
public:
  // An advert came, from the contact [known] (NULL: none), which it has not changed yet.
  void advertComes(const ContactInfo* known) {
    if (known) _before = *known;
    else _before.type = ADV_TYPE_NONE;
  }
  // What it made of the contact. True: a change to save as soon as any other. False: only times
  // are new, and their hour runs.
  bool advertIsNews(const ContactInfo& now, uint32_t now_ms) {
    if (!contactOnlyTimesNew(_before, now)) return true;
    timesMoved(now_ms);
    return false;
  }
  void timesMoved(uint32_t now_ms) { _times.changed(now_ms, CONTACT_TIMES_SAVE_MINUTES); }

  bool timesWait() const { return _times.dirty; }
  bool waiting() const { return _times.dirty || _failed.any() || _left; }
  // A save failed lately: a change does not get its 5 s, and the radio need not stay awake for it.
  bool holdsBack() const { return _failed.any(); }

  // The day of the files that were left is over: the next save is to write everything.
  bool leftDue(uint32_t now_ms) const { return _left && (uint32_t)(now_ms - _left_at) >= CONTACT_LEFT_TIMES_HOURS * 3600000UL; }

  // [change_due]: a real change has waited its 5 s.
  bool saveNow(uint32_t now_ms, bool change_due) {
    if (_failed.any()) return _failed.due(now_ms, change_due);
    return change_due || leftDue(now_ms) || _times.saveNow(now_ms, CONTACT_TIMES_SAVE_MINUTES);
  }
  // The list was written ([ok]), maybe but for files with new times ([left]), or could not be.
  void saved(bool ok, uint32_t now_ms, bool left = false) {
    _failed.saved(ok, now_ms);
    if (!ok) return;
    if (left && !_left) _left_at = now_ms;
    _left = left;
    _times.dirty = false;
  }
  void forget() {
    _times.dirty = false;
    _failed.forget();
    _left = false;
  }
};

// Whether the rescue console's `rm` took the contact list in use or a file of it: a board with a
// second file system keeps it there, in several files (ContactFiles.h). [path] is what follows the
// file system's name.
static inline bool contactsFileRemoved(const char* path, bool from_second, bool has_second) {
  path += strspn(path, "/");
  if (from_second != has_second || strncmp(path, "contacts3", 9) != 0) return false;
  return path[9] == 0 || (has_second && path[9] == '.' && path[10] >= '1' && path[10] <= '9' && path[11] == 0);
}
static inline bool channelsFileRemoved(const char* path, bool from_second, bool has_second) {
  return from_second == has_second && strcmp(path + strspn(path, "/"), "channels2") == 0;
}

// The advert that "Share" and "Export" send is a signed one as it was heard. An older one with the
// same content is as good: whoever has older content has it with an older time, and takes this
// one. It is written again once a day.
#define ADVERT_KEPT_SECS   86400UL

// On an nRF52 they share a file with a number of places, and each write erases the same page of its
// directory. So a place is written at most once in this time, for a new sender too: a full file then
// takes 10,000 writes a year, the erases a page is made for. With 100 places that is 3 days and 15 hours.
#define ADVERT_PLACE_KEPT_SECS(places)   ((places) * (365 * 86400UL / 10000))

static inline int advertKeyAt(const uint8_t advert[]) { return 2 + (advert[1] & 63) * ((advert[1] >> 6) + 1); }
static inline uint32_t advertTimeOf(const uint8_t advert[], int len) {
  uint32_t time = 0;
  if (len >= 2 && len >= advertKeyAt(advert) + PUB_KEY_SIZE + 4) memcpy(&time, &advert[advertKeyAt(advert) + PUB_KEY_SIZE], 4);
  return time;
}

// Both as Packet::writeTo() gives them for a flood without transport codes: header, path length,
// path, then key, time, signature and content. The path is not compared: sharing drops it.
static inline bool advertKeptIsGood(const uint8_t kept[], int kept_len, const uint8_t heard[], int heard_len,
                                    uint32_t kept_secs = ADVERT_KEPT_SECS) {
  const int before_content = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE;
  if (kept_len < 2 || heard_len < 2 || kept[0] != heard[0]) return false;
  const int k = advertKeyAt(kept), h = advertKeyAt(heard);
  const int content = heard_len - h - before_content;
  if (content < 0 || kept_len - k - before_content != content) return false;
  uint32_t kept_time, heard_time;
  memcpy(&kept_time, &kept[k + PUB_KEY_SIZE], 4);
  memcpy(&heard_time, &heard[h + PUB_KEY_SIZE], 4);
  return memcmp(&kept[k], &heard[h], PUB_KEY_SIZE) == 0 &&
         (uint32_t)(heard_time - kept_time) < kept_secs &&   // an earlier time counts as far away
         memcmp(&kept[k + before_content], &heard[h + before_content], content) == 0;
}
