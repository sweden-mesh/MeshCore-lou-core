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

// A save that failed is tried again after a minute, then after 2, 4, 8 and at most 16: on a full
// flash each try wears it as much as a save that worked.
#define CONTACT_RETRY_MILLIS         60000UL
#define CONTACT_RETRY_DOUBLINGS      4

// [before]: the contact as it was when the advert came, of type ADV_TYPE_NONE when it was not a
// saved contact. True when the advert brought nothing but new times.
static inline bool contactOnlyTimesNew(const ContactInfo& before, const ContactInfo& now) {
  return before.type != ADV_TYPE_NONE && before.type == now.type && before.flags == now.flags &&
         strncmp(before.name, now.name, sizeof(before.name)) == 0 &&
         before.gps_lat == now.gps_lat && before.gps_lon == now.gps_lon &&
         before.out_path_len == now.out_path_len &&
         memcmp(before.out_path, now.out_path, sizeof(before.out_path)) == 0;
}

// What of the contact list waits to be written, beside MeshCore's own 5 s for a real change.
class ContactSaves {
  ContactInfo _before;
  WaitingLazySave _times;    // the first change starts the hour: later ones would put it off for ever
  uint8_t _failures = 0;     // in a row; while there are any, the whole list waits
  uint32_t _failed_at = 0;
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
  bool waiting() const { return _times.dirty || _failures > 0; }
  // A save failed lately: a change does not get its 5 s, and the radio need not stay awake for it.
  bool holdsBack() const { return _failures > 0; }

  // [change_due]: a real change has waited its 5 s.
  bool saveNow(uint32_t now_ms, bool change_due) {
    if (_failures > 0) return (uint32_t)(now_ms - _failed_at) >= CONTACT_RETRY_MILLIS << (_failures - 1);
    return change_due || _times.saveNow(now_ms, CONTACT_TIMES_SAVE_MINUTES);
  }
  // The whole list was written ([ok]) or could not be.
  void saved(bool ok, uint32_t now_ms) {
    if (ok) return forget();
    if (_failures <= CONTACT_RETRY_DOUBLINGS) _failures++;
    _failed_at = now_ms;
  }
  void forget() {
    _times.dirty = false;
    _failures = 0;
  }
};

// Whether the rescue console's `rm` took the contact list in use: a board with a second file
// system keeps it there. [path] is what follows the file system's name.
static inline bool contactsFileRemoved(const char* path, bool from_second, bool has_second) {
  return from_second == has_second && strcmp(path + strspn(path, "/"), "contacts3") == 0;
}

// The advert that "Share" and "Export" send is a signed one as it was heard. An older one with the
// same content is as good: whoever has older content has it with an older time, and takes this
// one. It is written again once a day, because a full file gives up the one written longest ago.
#define ADVERT_KEPT_SECS   86400UL

// Both as Packet::writeTo() gives them for a flood without transport codes: header, path length,
// path, then key, time, signature and content. The path is not compared: sharing drops it.
static inline bool advertKeptIsGood(const uint8_t kept[], int kept_len, const uint8_t heard[], int heard_len) {
  const int before_content = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE;
  if (kept_len < 2 || heard_len < 2 || kept[0] != heard[0]) return false;
  const int k = 2 + (kept[1] & 63) * ((kept[1] >> 6) + 1);
  const int h = 2 + (heard[1] & 63) * ((heard[1] >> 6) + 1);
  const int content = heard_len - h - before_content;
  if (content < 0 || kept_len - k - before_content != content) return false;
  uint32_t kept_time, heard_time;
  memcpy(&kept_time, &kept[k + PUB_KEY_SIZE], 4);
  memcpy(&heard_time, &heard[h + PUB_KEY_SIZE], 4);
  return memcmp(&kept[k], &heard[h], PUB_KEY_SIZE) == 0 &&
         (uint32_t)(heard_time - kept_time) < ADVERT_KEPT_SECS &&   // an earlier time counts as far away
         memcmp(&kept[k + before_content], &heard[h + before_content], content) == 0;
}
