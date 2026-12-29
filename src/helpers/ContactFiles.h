#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <new>
#include "ContactInfo.h"
#include "ContactSaves.h"
#include "RtcBackup.h"

// The contact list in files of 50 (lou-25, nRF52): /contacts3, /contacts3.1 and so on, each a list as MeshCore writes it.
//
// Only a file that something changed in is written, beside its old version, so a power cut leaves the old or the new one. That
// needs room for 50 contacts; the whole list twice does not fit from 240 on. Older firmware reads /contacts3 alone.
//
// A contact stays in its file until it is removed, and a new one goes to the first file with room. What is where is read from
// the files at each save, so nothing of it is kept in memory. Two files can hold the same contact after a power cut while a longer
// /contacts3 is split, or when older firmware has been in use. Then the one in the lower file is as new or newer:
//  - the split copies what stands at the end of /contacts3, as it stands there, before it shortens it;
//  - the higher files are written first, so an older one goes before the newer one is changed or removed;
//  - older firmware writes /contacts3 only.
//
// A file where only times are new can be left for later: that is most of them, every hour, and each write wears the flash. But the
// newest stamp in the files is always the newest in the list, for two reasons: a clock without a battery starts at it, and an app that
// has synced asks next for what is later than the newest stamp it was told. So the clock at start is never behind the newest stamp an app
// has been told, unless that contact was removed afterwards.
//
// Tested with the core's real littlefs in planning/firmware/nrf52-storage/contacts-files-sim.

#define CONTACTS_PER_FILE     50     // littlefs 1.7 damages a file cut to a length that ends a block; whole 50s never do
#define CONTACT_FILES         8
#define CONTACT_RECORD_SIZE  152

static inline const char* contactFileName(int n, char (&name)[16]) {
  snprintf(name, sizeof(name), n ? "/contacts3.%d" : "/contacts3", n);
  return name;
}

// As DataStore::loadContacts() reads it.
static inline void contactToRecord(const ContactInfo& c, uint8_t (&r)[CONTACT_RECORD_SIZE]) {
  memcpy(r, c.id.pub_key, 32);
  memcpy(&r[32], c.name, 32);
  r[64] = c.type;
  r[65] = c.flags;
  r[66] = 0;   // unused
  memcpy(&r[67], &c.sync_since, 4);
  r[71] = c.out_path_len;
  memcpy(&r[72], &c.last_advert_timestamp, 4);
  memcpy(&r[76], c.out_path, 64);
  memcpy(&r[140], &c.lastmod, 4);
  memcpy(&r[144], &c.gps_lat, 4);
  memcpy(&r[148], &c.gps_lon, 4);
}

static inline void contactFromRecord(const uint8_t (&r)[CONTACT_RECORD_SIZE], ContactInfo& c) {
  memcpy(c.id.pub_key, r, 32);
  memcpy(c.name, &r[32], 32);
  c.type = r[64];
  c.flags = r[65];
  memcpy(&c.sync_since, &r[67], 4);
  c.out_path_len = r[71];
  memcpy(&c.last_advert_timestamp, &r[72], 4);
  memcpy(c.out_path, &r[76], 64);
  memcpy(&c.lastmod, &r[140], 4);
  memcpy(&c.gps_lat, &r[144], 4);
  memcpy(&c.gps_lon, &r[148], 4);
}

// FS: the file calls of the nRF52 core. GET: `get(i, c)` gives the contact in slot i, false when it is not one to save.
template <class FS, class GET>
class ContactFiles {
  static const uint8_t NOWHERE = 0xFF;

  FS& _fs;
  const uint8_t _for_reading, _for_writing;
  const int _slots;
  GET& _get;
  uint8_t* _file_of;     // for each slot: the file that holds its contact
  int _in_first = 0;     // records in /contacts3, also those that are no longer wanted
  uint16_t _count[CONTACT_FILES];
  bool _changed[CONTACT_FILES];
  bool _times[CONTACT_FILES];        // times are new in it
  uint32_t _newest[CONTACT_FILES];   // the newest stamp that stands in it
  ContactInfo _c, _stored;
  uint8_t _new[CONTACT_RECORD_SIZE], _old[CONTACT_RECORD_SIZE];
  char _name[16];
  bool _refused = false;             // a file could be opened, but did not take what was to go in it

  bool refused(int n, bool opened) {
    _refused = opened || !_fs.exists(contactFileName(n, _name));     // one that can't be made either; one that is there and can't be opened: no memory
    return false;
  }

  int32_t sizeOf(int n) {
    auto file = _fs.open(contactFileName(n, _name), _for_reading);
    if (!file) return -1;
    const int32_t size = file.size();
    file.close();
    return size;
  }

  // The slot of the contact in _old, which then lies in _c. Not one that another record was found for.
  int slotOf(int first) {
    for (int k = 0; k < _slots; k++) {
      const int i = (first + k) % _slots;
      if (_file_of[i] == NOWHERE && _get(i, _c) && memcmp(_c.id.pub_key, _old, PUB_KEY_SIZE) == 0) return i;
    }
    return -1;
  }

  // The stamp when it can be a time, as BaseChatMesh::bootstrapRTCfromContacts() judges it, or 0.
  static uint32_t stampOf(const ContactInfo& c) {
    return rtcStampTellsTheTime(c.lastmod, rtcBuildDayEpoch(__DATE__)) ? c.lastmod : 0;
  }

  // Finds out what is where, and which files are not as they should be.
  bool look() {
    memset(_file_of, NOWHERE, _slots);
    int next = 0;     // the files mostly follow the order of the list
    for (int n = 0; n < CONTACT_FILES; n++) {
      _count[n] = 0;
      _changed[n] = _times[n] = false;
      _newest[n] = 0;
      auto file = _fs.open(contactFileName(n, _name), _for_reading);
      if (!file) {
        if (_fs.exists(_name)) return false;   // no memory to open it: not the same as no file
        _changed[n] = n == 0;
        continue;
      }
      const int records = file.size() / CONTACT_RECORD_SIZE;
      int r = 0;
      while (r < records && file.read(_old, CONTACT_RECORD_SIZE) == CONTACT_RECORD_SIZE) {
        r++;
        contactFromRecord(_old, _stored);
        if (stampOf(_stored) > _newest[n]) _newest[n] = stampOf(_stored);
        const int i = slotOf(next);
        if (i < 0) { _changed[n] = true; continue; }   // removed, or in a lower file too
        _file_of[i] = n;
        _count[n]++;
        next = i + 1;
        contactToRecord(_c, _new);
        if (memcmp(_new, _old, CONTACT_RECORD_SIZE) != 0) (contactOnlyTimesNew(_stored, _c) ? _times[n] : _changed[n]) = true;
      }
      if (file.size() != (uint32_t)r * CONTACT_RECORD_SIZE) _changed[n] = true;
      if (n == 0) _in_first = r;
      file.close();
    }
    return true;
  }

  // The core's close() does not say when it failed.
  bool holds(int n) {
    auto file = _fs.open(contactFileName(n, _name), _for_reading);
    const bool opened = (bool)file;
    bool same = opened && file.size() == (uint32_t)_count[n] * CONTACT_RECORD_SIZE;
    for (int i = 0; same && i < _slots; i++) {
      if (_file_of[i] != n) continue;
      _get(i, _c);
      contactToRecord(_c, _new);
      same = file.read(_old, CONTACT_RECORD_SIZE) == CONTACT_RECORD_SIZE && memcmp(_new, _old, CONTACT_RECORD_SIZE) == 0;
    }
    if (opened) file.close();
    return same || refused(n, opened);
  }

  bool write(int n) {
    contactFileName(n, _name);
    if (n > 0 && _count[n] == 0) return _fs.remove(_name);
    {
      auto file = _fs.open(_name, _for_writing);
      const bool opened = (bool)file;
      bool ok = opened && file.seek(0) && file.truncate(0);
      for (int i = 0; ok && i < _slots; i++) {
        if (_file_of[i] != n) continue;
        _get(i, _c);
        contactToRecord(_c, _new);
        ok = file.write(_new, CONTACT_RECORD_SIZE) == CONTACT_RECORD_SIZE;
      }
      if (opened) file.close();   // littlefs keeps the old file after a write that failed
      if (!ok) return refused(n, opened);
    }
    return holds(n);
  }

  bool writeChanged(int lowest) {
    for (int n = CONTACT_FILES - 1; n >= lowest; n--) if (_changed[n] && !write(n)) return false;
    return true;
  }

  // Adds [many] records of /contacts3, from number [at] on, to the end of file [n].
  bool copyFromFirst(int at, int many, int n) {
    auto from = _fs.open(contactFileName(0, _name), _for_reading);
    auto to = _fs.open(contactFileName(n, _name), _for_writing);     // stands at its end
    const bool opened = from && to;
    bool ok = opened && from.seek((uint32_t)at * CONTACT_RECORD_SIZE);
    for (int r = 0; ok && r < many; r++) {
      ok = from.read(_old, CONTACT_RECORD_SIZE) == CONTACT_RECORD_SIZE && to.write(_old, CONTACT_RECORD_SIZE) == CONTACT_RECORD_SIZE;
    }
    if (from) from.close();
    if (to) to.close();
    _count[n] += many;
    if (!ok) return refused(n, opened);
    const int32_t size = sizeOf(n);
    return size == (int32_t)_count[n] * CONTACT_RECORD_SIZE || refused(n, size >= 0);
  }

  // A longer /contacts3, from other firmware, goes to the other files from its end: there is no room for all of it twice.
  bool splitFirst() {
    for (int all = _in_first; all > CONTACTS_PER_FILE;) {
      const int rest = (all - 1) / CONTACTS_PER_FILE * CONTACTS_PER_FILE;
      for (int at = rest, n = 1; at < all; n++) {
        if (n == CONTACT_FILES) return false;
        const int room = CONTACTS_PER_FILE - _count[n], many = room < all - at ? room : all - at;
        if (many <= 0) continue;
        if (!copyFromFirst(at, many, n)) return false;
        at += many;
      }
      auto file = _fs.open(contactFileName(0, _name), _for_writing);
      if (!file) return false;
      file.truncate((uint32_t)rest * CONTACT_RECORD_SIZE);
      file.close();
      if (sizeOf(0) != (int32_t)rest * CONTACT_RECORD_SIZE) return false;
      all = rest;
    }
    return true;
  }

  bool placeNew() {
    int n = 0;
    for (int i = 0; i < _slots; i++) {
      if (_file_of[i] != NOWHERE || !_get(i, _c)) continue;
      while (n < CONTACT_FILES && _count[n] >= CONTACTS_PER_FILE) n++;
      if (n == CONTACT_FILES) return false;
      _file_of[i] = n;
      _count[n]++;
      _changed[n] = true;
    }
    return true;
  }

  // Of the files where only times are new: those to write now. True when some are left.
  bool leaveTimes() {
    uint32_t newest = 0, stands = 0;
    int in = 0;
    for (int i = 0; i < _slots; i++) {
      if (_file_of[i] != NOWHERE && _get(i, _c) && stampOf(_c) > newest) {
        newest = stampOf(_c);
        in = _file_of[i];
      }
    }
    for (int n = 0; n < CONTACT_FILES; n++) {
      if (_newest[n] > newest) _changed[n] = true;     // from before the clock was set back
      if (!_changed[n] && _newest[n] > stands) stands = _newest[n];
    }
    if (stands < newest) _changed[in] = true;
    bool left = false;
    for (int n = 0; n < CONTACT_FILES; n++) left |= _times[n] && !_changed[n];
    return left;
  }

public:
  ContactFiles(FS& fs, uint8_t for_reading, uint8_t for_writing, int slots, GET& get)
      : _fs(fs), _for_reading(for_reading), _for_writing(for_writing), _slots(slots), _get(get) {
    _file_of = (uint8_t*)malloc(slots + 1);
  }
  ~ContactFiles() { free(_file_of); }
  ContactFiles(const ContactFiles&) = delete;

  // True when the files hold the whole list and nothing else. With [times_left] files where only times are new may be left, and it
  // says whether some were.
  bool save(bool* times_left) {
    if (!_file_of || !look()) return false;
    if (_count[0] > CONTACTS_PER_FILE && !(writeChanged(1) && splitFirst() && look())) return false;
    if (!placeNew()) return false;
    if (times_left) *times_left = leaveTimes();
    else for (int n = 0; n < CONTACT_FILES; n++) _changed[n] |= _times[n];
    return writeChanged(0);
  }
  bool refused() const { return _refused; }
};

// [slots]: how many there are to ask `get` for. `make_room()` is asked once, when a file did not take what was written: true when it made
// room, and the save is tried again. After older firmware has heard many of the contacts in the other files anew, they all stand in
// /contacts3 too, and there is no room to clear them out of the others.
template <class FS, class GET, class ROOM>
bool saveContactFiles(FS& fs, uint8_t for_reading, uint8_t for_writing, int slots, GET get, bool* times_left, ROOM make_room) {
  auto* files = new (std::nothrow) ContactFiles<FS, GET>(fs, for_reading, for_writing, slots, get);
  bool ok = false;
  for (int tries = 0; files && !ok && tries < 2; tries++) {   // one call of save(): a second one costs 300 bytes of stack
    if (tries && !(files->refused() && make_room())) break;
    ok = files->save(times_left);
  }
  delete files;
  return ok;
}
