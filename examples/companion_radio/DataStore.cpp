#include <Arduino.h>
#include <helpers/TwoCopies.h>
#include <helpers/KeepOldFile.h>
#include <helpers/ContactFiles.h>
#include <helpers/RtcBackup.h>
#include "DataStore.h"

#if defined(EXTRAFS) || defined(QSPIFLASH)
  #define MAX_BLOBRECS 100
#else
  #define MAX_BLOBRECS 20
#endif

DataStore::DataStore(FILESYSTEM& fs, mesh::RTCClock& clock) : _fs(&fs), _fsExtra(nullptr), _clock(&clock),
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    identity_store(fs, "")
#elif defined(RP2040_PLATFORM)
    identity_store(fs, "/identity")
#else
    identity_store(fs, "/identity")
#endif
{
}

#if defined(EXTRAFS) || defined(QSPIFLASH)
DataStore::DataStore(FILESYSTEM& fs, FILESYSTEM& fsExtra, mesh::RTCClock& clock) : _fs(&fs), _fsExtra(&fsExtra), _clock(&clock),
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    identity_store(fs, "")
#elif defined(RP2040_PLATFORM)
    identity_store(fs, "/identity")
#else
    identity_store(fs, "/identity")
#endif
{
}
#endif

static File openWrite(FILESYSTEM* fs, const char* filename) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  fs->remove(filename);
  return fs->open(filename, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return fs->open(filename, "w");
#else
  return fs->open(filename, "w", true);
#endif
}

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  static uint32_t _ContactsChannelsTotalBlocks = 0;
#endif

void DataStore::begin() {
#if defined(RP2040_PLATFORM)
  identity_store.begin();
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _ContactsChannelsTotalBlocks = _getContactsChannelsFS()->_getFS()->cfg->block_count;
  checkAdvBlobFile();
  #if defined(EXTRAFS) || defined(QSPIFLASH)
  migrateToSecondaryFS();
  #endif
#else
  // init 'blob store' support
  _fs->mkdir("/bl");
#endif
}

#if defined(ESP32)
  #include <SPIFFS.h>
  #include <nvs_flash.h>
#elif defined(RP2040_PLATFORM)
  #include <LittleFS.h>
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #if defined(QSPIFLASH)
    #include <CustomLFS_QSPIFlash.h>
  #elif defined(EXTRAFS)
    #include <CustomLFS.h>
  #else 
    #include <InternalFileSystem.h>
  #endif
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
int _countLfsBlock(void *p, lfs_block_t block){
      if (block > _ContactsChannelsTotalBlocks) {
        MESH_DEBUG_PRINTLN("ERROR: Block %d exceeds filesystem bounds - CORRUPTION DETECTED!", block);
        return LFS_ERR_CORRUPT;  // return error to abort lfs_traverse() gracefully
    }
  lfs_size_t *size = (lfs_size_t*) p;
  *size += 1;
    return 0;
}

lfs_ssize_t _getLfsUsedBlockCount(FILESYSTEM* fs) {
  lfs_size_t size = 0;
  int err = lfs_traverse(fs->_getFS(), _countLfsBlock, &size);
  if (err) {
    MESH_DEBUG_PRINTLN("ERROR: lfs_traverse() error: %d", err);
    return 0;
  }
  return size;
}

// lou: is there room for a new file of so many bytes beside the old one? (helpers/KeepOldFile.h)
static bool roomBeside(FILESYSTEM* fs, uint32_t bytes) {
  const lfs_config* config = fs->_getFS()->cfg;
  const lfs_ssize_t used = _getLfsUsedBlockCount(fs);
  return used > 0 && keepOldFits(config->block_count, used, config->block_size, bytes);
}
#endif

uint32_t DataStore::getStorageUsedKb() const {
#if defined(ESP32)
  return SPIFFS.usedBytes() / 1024;
#elif defined(RP2040_PLATFORM)
  FSInfo info;
  info.usedBytes = 0;
  _fs->info(info);
  return info.usedBytes / 1024;
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  const lfs_config* config = _getContactsChannelsFS()->_getFS()->cfg;
  int usedBlockCount = _getLfsUsedBlockCount(_getContactsChannelsFS());
  int usedBytes = config->block_size * usedBlockCount;
  return usedBytes / 1024;
#else
  return 0;
#endif
}

uint32_t DataStore::getStorageTotalKb() const {
#if defined(ESP32)
  return SPIFFS.totalBytes() / 1024;
#elif defined(RP2040_PLATFORM)
  FSInfo info;
  info.totalBytes = 0;
  _fs->info(info);
  return info.totalBytes / 1024;
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  const lfs_config* config = _getContactsChannelsFS()->_getFS()->cfg;
  int totalBytes = config->block_size * config->block_count;
  return totalBytes / 1024;
#else
  return 0;
#endif
}

// lou: the second copies (helpers/TwoCopies.h). The key's is a second file of the identity store;
// the settings' is /prefs.bak beside /prefs.json.
#define LOU_PREFS_COPY "/prefs.bak"

bool DataStore::loadBackupIdentity(mesh::LocalIdentity &identity) {
  return identity_store.load("_bak", identity);
}
bool DataStore::saveBackupIdentity(const mesh::LocalIdentity &identity) {
  return identity_store.save("_bak", identity);
}
bool DataStore::loadBackupPrefs(NodePrefs& prefs) {
  if (!_fs->exists(LOU_PREFS_COPY)) return false;
  File file = openRead(_fs, LOU_PREFS_COPY);
  if (!file) return false;
  bool ok = prefs.loadSerial(file);
  file.close();
  return ok;
}
bool DataStore::prefsHaveLouKeys(bool backup) {
  const char* name = backup ? LOU_PREFS_COPY : "/prefs.json";
  if (!_fs->exists(name)) return false;
  File f = openRead(_fs, name);
  if (!f) return false;
  WordInText lou("lou_lowbatt");
  uint8_t buf[64];
  int n;
  while (!lou.seen && (n = f.read(buf, sizeof(buf))) > 0) lou.feed(buf, n);
  f.close();
  return lou.seen;
}
bool DataStore::prefsCopiesAlike() {
  if (!_fs->exists("/prefs.json") || !_fs->exists(LOU_PREFS_COPY)) return false;
  File a = openRead(_fs, "/prefs.json"), b = openRead(_fs, LOU_PREFS_COPY);
  bool alike = a && b;
  uint8_t x[64], y[64];
  while (alike) {
    int n = a.read(x, sizeof(x)), m = b.read(y, sizeof(y));
    if (n != m || (n > 0 && memcmp(x, y, n) != 0)) alike = false;
    if (n <= 0) break;
  }
  if (a) a.close();
  if (b) b.close();
  return alike;
}
bool DataStore::copyPrefs(bool to_backup) {
  const char* from = to_backup ? "/prefs.json" : LOU_PREFS_COPY;
  const char* to = to_backup ? LOU_PREFS_COPY : "/prefs.json";
  File in = openRead(_fs, from);
  if (!in) return false;
  File out = ::openWrite(_fs, to);
  if (!out) { in.close(); return false; }
  uint8_t buf[64];
  bool ok = true;
  int n;
  while (ok && (n = in.read(buf, sizeof(buf))) > 0) ok = out.write(buf, n) == (size_t)n;
  in.close();
  out.close();
  if (!ok) _fs->remove(to);
  return ok;
}

File DataStore::openForWrite(const char* filename) {
  return ::openWrite(_fs, filename);
}

File DataStore::openRead(const char* filename) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return _fs->open(filename, FILE_O_READ);
#elif defined(RP2040_PLATFORM)
  return _fs->open(filename, "r");
#else
  return _fs->open(filename, "r", false);
#endif
}

File DataStore::openRead(FILESYSTEM* fs, const char* filename) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(filename, FILE_O_READ);
#elif defined(RP2040_PLATFORM)
  return fs->open(filename, "r");
#else
  return fs->open(filename, "r", false);
#endif
}

bool DataStore::removeFile(const char* filename) {
  // lou: asked first. Removing a file that is not there makes the ESP32 core print an error line
  // on the serial port, which a companion's app reads frames from.
  if (!_fs->exists(filename)) return false;
  return _fs->remove(filename);
}

bool DataStore::removeFile(FILESYSTEM* fs, const char* filename) {
  return fs->remove(filename);
}

bool DataStore::formatFileSystem() {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  if (_fsExtra == nullptr) {
    return _fs->format();
  } else {
    return _fs->format() && _fsExtra->format();
  }
#elif defined(RP2040_PLATFORM)
  return LittleFS.format();
#elif defined(ESP32)
  bool fs_success = ((fs::SPIFFSFS *)_fs)->format();
  esp_err_t nvs_err = nvs_flash_erase(); // no need to reinit, will be done by reboot
  return fs_success && (nvs_err == ESP_OK);
#else
  #error "need to implement format()"
#endif
}

#if defined(NRF52_PLATFORM) && defined(EXTRAFS)
  #include "flash/flash_nrf5x.h"
  #include "helpers/OldKeyCopy.h"

// lou: the second file system once held the key (migrateToSecondaryFS above). What is left of it goes, through
// the core's own page cache, which both file systems use.
static void wipeOldKeyCopies(mesh::LocalIdentity& identity) {
  static const uint32_t EXTRA_AT = 0xD4000, EXTRA_SIZE = 0x19000;   // ExtraFS in main.cpp
  static const uint8_t zeros[PRV_KEY_SIZE] = {0};
  uint8_t key[PRV_KEY_SIZE];
  if (identity.writeTo(key, sizeof(key)) != sizeof(key)) return;
  int n = wipeKeyCopies((const uint8_t*)EXTRA_AT, EXTRA_SIZE, key, sizeof(key),
                        [](size_t at, size_t len) { flash_nrf5x_write(EXTRA_AT + at, zeros, len); });
  if (n) flash_nrf5x_flush();
}
#endif

bool DataStore::loadMainIdentity(mesh::LocalIdentity &identity) {
  if (!identity_store.load("_main", identity)) return false;
#if defined(NRF52_PLATFORM) && defined(EXTRAFS)
  // A file still there (its removal failed) is copied back at the next start: it stays whole.
  if (_fsExtra && !_fsExtra->exists("/_main.id")) wipeOldKeyCopies(identity);
#endif
  return true;
}

bool DataStore::saveMainIdentity(const mesh::LocalIdentity &identity) {
  return identity_store.save("_main", identity);
}

void DataStore::loadPrefs(NodePrefs& prefs) {
  if (_fs->exists("/prefs.json")) {
    File file = openRead(_fs, "/prefs.json");
    if (file) {
      _prefs_loaded_ok = prefs.loadSerial(file);   // new Serial prefs
      file.close();
    }
  } else if (_fs->exists("/new_prefs")) {
    loadPrefsInt("/new_prefs", prefs);
    if (savePrefs(prefs) ) {                // save to new format
      //_fs->remove("/new_prefs"); // remove old
    }
  }
}

void DataStore::loadPrefsInt(const char *filename, NodePrefs& _prefs) {
  File file = openRead(_fs, filename);
  if (file) {
    uint8_t pad[8];

    file.read((uint8_t *)&_prefs.airtime_factor, sizeof(float));                           // 0
    file.read((uint8_t *)_prefs.node_name, sizeof(_prefs.node_name));                      // 4
    file.read(pad, 4);                                                                     // 36
    file.read((uint8_t *)&_prefs.node_lat, sizeof(_prefs.node_lat));                       // 40
    file.read((uint8_t *)&_prefs.node_lon, sizeof(_prefs.node_lon));                       // 48
    file.read((uint8_t *)&_prefs.freq, sizeof(_prefs.freq));                               // 56
    file.read((uint8_t *)&_prefs.sf, sizeof(_prefs.sf));                                   // 60
    file.read((uint8_t *)&_prefs.cr, sizeof(_prefs.cr));                                   // 61
    file.read((uint8_t *)&_prefs._client_repeat, sizeof(_prefs._client_repeat));             // 62
    file.read((uint8_t *)&_prefs.manual_add_contacts, sizeof(_prefs.manual_add_contacts)); // 63
    file.read((uint8_t *)&_prefs.bw, sizeof(_prefs.bw));                                   // 64
    file.read((uint8_t *)&_prefs.tx_power_dbm, sizeof(_prefs.tx_power_dbm));               // 68
    file.read((uint8_t *)&_prefs.telemetry_mode_base, sizeof(_prefs.telemetry_mode_base)); // 69
    file.read((uint8_t *)&_prefs.telemetry_mode_loc, sizeof(_prefs.telemetry_mode_loc));   // 70
    file.read((uint8_t *)&_prefs.telemetry_mode_env, sizeof(_prefs.telemetry_mode_env));   // 71
    file.read((uint8_t *)&_prefs.rx_delay_base, sizeof(_prefs.rx_delay_base));             // 72
    file.read((uint8_t *)&_prefs.advert_loc_policy, sizeof(_prefs.advert_loc_policy));     // 76
    file.read((uint8_t *)&_prefs.multi_acks, sizeof(_prefs.multi_acks));                   // 77
    file.read((uint8_t *)&_prefs.path_hash_mode, sizeof(_prefs.path_hash_mode));           // 78
    file.read(pad, 1);                                                                     // 79
    file.read((uint8_t *)&_prefs.ble_pin, sizeof(_prefs.ble_pin));                         // 80
    file.read((uint8_t *)&_prefs.buzzer_quiet, sizeof(_prefs.buzzer_quiet));               // 84
    file.read((uint8_t *)&_prefs.gps_enabled, sizeof(_prefs.gps_enabled));                 // 85
    file.read((uint8_t *)&_prefs.gps_interval, sizeof(_prefs.gps_interval));               // 86
    file.read((uint8_t *)&_prefs.autoadd_config, sizeof(_prefs.autoadd_config));           // 87
    file.read((uint8_t *)&_prefs.autoadd_max_hops, sizeof(_prefs.autoadd_max_hops));       // 88
    file.read((uint8_t *)&_prefs.rx_boosted_gain, sizeof(_prefs.rx_boosted_gain));         // 89
    file.read((uint8_t *)_prefs.default_scope_name, sizeof(_prefs.default_scope_name));    // 90
    file.read((uint8_t *)_prefs.default_scope_key, sizeof(_prefs.default_scope_key));     // 121

    // migrate old fields
    _prefs.setRepeatEn(_prefs._client_repeat != 0);

    file.close();
  }
}

bool DataStore::savePrefs(NodePrefs& _prefs) {
  File file = openWrite(_fs, "/prefs.json");
  if (file) {
    bool success = _prefs.saveSerial(file);
    file.close();
    return success;
  }
  return false;
}

void DataStore::loadContacts(DataStoreHost* host, uint8_t which) {
#if defined(NRF52_PLATFORM)   // lou: in files of 50 (helpers/ContactFiles.h)
  const int files = CONTACT_FILES;
#else
  const int files = 1;
#endif
  bool full = false;
  _unread_contacts = 0;
  for (int n = 0; n < files && !full; n++) {
    if (!(which >> n & 1)) continue;
    char name[16];
    File file = openRead(_getContactsChannelsFS(), contactFileName(n, name));
    if (file) {
      while (!full) {
        ContactInfo c;
        uint8_t pub_key[32];
        uint8_t unused;

        bool success = (file.read(pub_key, 32) == 32);
        success = success && (file.read((uint8_t *)&c.name, 32) == 32);
        success = success && (file.read(&c.type, 1) == 1);
        success = success && (file.read(&c.flags, 1) == 1);
        success = success && (file.read(&unused, 1) == 1);
        success = success && (file.read((uint8_t *)&c.sync_since, 4) == 4); // was 'reserved'
        success = success && (file.read((uint8_t *)&c.out_path_len, 1) == 1);
        success = success && (file.read((uint8_t *)&c.last_advert_timestamp, 4) == 4);
        success = success && (file.read(c.out_path, 64) == 64);
        success = success && (file.read((uint8_t *)&c.lastmod, 4) == 4);
        success = success && (file.read((uint8_t *)&c.gps_lat, 4) == 4);
        success = success && (file.read((uint8_t *)&c.gps_lon, 4) == 4);

        if (!success) break; // EOF

        // lou: a change stamp that cannot be a time (a clock that was once decades ahead) is
        // set to the firmware's own earliest time, so an app's "contacts changed since" sees
        // later changes again. Not to 0: the listing leaves out a contact stamped 0.
        c.lastmod = rtcStampOrEarliest(c.lastmod, rtcBuildDayEpoch(__DATE__));

        c.id = mesh::Identity(pub_key);
        if (files > 1 && host->hasContact(pub_key)) continue;   // lou: the one in the lower file is as new or newer
        if (!host->onContactLoaded(c)) full = true;
      }
      file.close();
    } else if (files > 1 && _getContactsChannelsFS()->exists(name)) {
      _unread_contacts |= 1 << n;   // lou: no memory to open it
    }
  }
}

void DataStore::removeContactParts() {
  char name[16];
  for (int n = 1; _fsExtra && n < CONTACT_FILES; n++) {
    if (_fsExtra->exists(contactFileName(n, name))) _fsExtra->remove(name);
  }
}

#if defined(NRF52_PLATFORM)
// lou: on its own, so that its large stack frame is not there while saveContacts() reads files again.
static bool __attribute__((noinline)) writeContactFiles(FILESYSTEM* fs, DataStoreHost* host, bool (*filter)(const ContactInfo& c), bool* times_left) {
  int slots = 0;
  {
    ContactInfo c;
    while (host->getContactForSave(slots, c)) slots++;
  }
  return saveContactFiles(*fs, FILE_O_READ, FILE_O_WRITE, slots, [=](int i, ContactInfo& c) {
    return host->getContactForSave(i, c) && (!filter || filter(c));
  }, times_left, [fs] {     // the adverts for "Share" go: they come again when they are heard
    return _getLfsUsedBlockCount(fs) > 0 && !roomBeside(fs, CONTACTS_PER_FILE * CONTACT_RECORD_SIZE) && fs->remove("/adv_blobs");
  });
}
#endif

bool DataStore::saveContacts(DataStoreHost* host, bool (*filter)(const ContactInfo& c), bool* times_left) {
#if defined(NRF52_PLATFORM)   // lou: a power cut leaves the old contacts or the new ones (helpers/ContactFiles.h)
  if (_unread_contacts) loadContacts(host, _unread_contacts);   // else their files would be written without them
  return !_unread_contacts && writeContactFiles(_getContactsChannelsFS(), host, filter, times_left);
#else
  uint32_t bytes = 0;
  const auto write = [&](File& file) -> bool {   // lou: false when it could not write them all
    uint32_t idx = 0;
    ContactInfo c;
    uint8_t unused = 0;

    while (host->getContactForSave(idx, c)) {
      if (filter && !filter(c)) {
        idx++;  // advance to next contact
        continue;
      }
      bool success = (file.write(c.id.pub_key, 32) == 32);
      success = success && (file.write((uint8_t *)&c.name, 32) == 32);
      success = success && (file.write(&c.type, 1) == 1);
      success = success && (file.write(&c.flags, 1) == 1);
      success = success && (file.write(&unused, 1) == 1);
      success = success && (file.write((uint8_t *)&c.sync_since, 4) == 4);
      success = success && (file.write((uint8_t *)&c.out_path_len, 1) == 1);
      success = success && (file.write((uint8_t *)&c.last_advert_timestamp, 4) == 4);
      success = success && (file.write(c.out_path, 64) == 64);
      success = success && (file.write((uint8_t *)&c.lastmod, 4) == 4);
      success = success && (file.write((uint8_t *)&c.gps_lat, 4) == 4);
      success = success && (file.write((uint8_t *)&c.gps_lon, 4) == 4);

      if (!success) return false; // write failed

      bytes += 152;
      idx++;  // advance to next contact
    }
    return true;
  };
  File file = openWrite(_getContactsChannelsFS(), "/contacts3");
  if (!file) return false;
  bool ok = write(file);
  file.close();
  if (ok && bytes > 0) {   // the last bytes are written by close(), which does not say when it failed
    file = openRead(_getContactsChannelsFS(), "/contacts3");
    ok = file && file.size() == bytes;
    if (file) file.close();
  }
  return ok;
#endif
}

// ---- lou: the time of the radio's own last advert (helpers/OwnAdvertTime.h) ----
OwnAdvertTime DataStore::ownAdvert() {
  OwnAdvertTime last;
  for (const char* name : OWN_ADVERT_FILES) {
    uint8_t rec[OWN_ADVERT_RECORD_SIZE];
    if (!_fs->exists(name)) continue;
    File file = openRead(name);
    if (!file) continue;
    if (file.read(rec, sizeof(rec)) == sizeof(rec)) last.take(rec);
    file.close();
  }
  return last;
}
uint32_t DataStore::loadAdvertTime() { return ownAdvert().time; }

bool DataStore::saveAdvertTime(uint32_t time) {
  const OwnAdvertTime last = ownAdvert();
  if (last.number && last.time == time) return true;
  uint8_t rec[OWN_ADVERT_RECORD_SIZE];
  File file = openForWrite(last.next(time, rec));
  if (!file) return false;
  file.write(rec, sizeof(rec));
  file.close();                          // does not say when it failed
  return ownAdvert().time == time;
}

void DataStore::loadChannels(DataStoreHost* host) {
    File file = openRead(_getContactsChannelsFS(), "/channels2");
    if (file) {
      bool full = false;
      uint8_t channel_idx = 0;
      while (!full) {
        ChannelDetails ch;
        uint8_t unused[4];

        bool success = (file.read(unused, 4) == 4);
        success = success && (file.read((uint8_t *)ch.name, 32) == 32);
        success = success && (file.read((uint8_t *)ch.channel.secret, 32) == 32);

        if (!success) break; // EOF

        if (host->onChannelLoaded(channel_idx, ch)) {
          channel_idx++;
        } else {
          full = true;
        }
      }
      file.close();
    }
}

bool DataStore::saveChannels(DataStoreHost* host) {
  const auto write = [&](File& file) -> bool {   // lou: false when it could not write them all
    uint8_t channel_idx = 0;
    ChannelDetails ch;
    uint8_t unused[4];
    memset(unused, 0, 4);

    while (host->getChannelForSave(channel_idx, ch)) {
      bool success = (file.write(unused, 4) == 4);
      success = success && (file.write((uint8_t *)ch.name, 32) == 32);
      success = success && (file.write((uint8_t *)ch.channel.secret, 32) == 32);

      if (!success) return false; // write failed
      channel_idx++;
    }
    return true;
  };
#if defined(NRF52_PLATFORM)   // lou: a power cut leaves the old list or the new one
  uint32_t bytes = 0;
  {
    ChannelDetails ch;
    for (uint8_t i = 0; host->getChannelForSave(i, ch); i++) bytes += 68;
  }
  const bool ok = keepOldWrite(*_getContactsChannelsFS(), "/channels2", FILE_O_WRITE, roomBeside(_getContactsChannelsFS(), bytes), write);
#else
  File file = openWrite(_getContactsChannelsFS(), "/channels2");
  if (!file) return false;
  const bool ok = write(file);
  file.close();
#endif
  return ok && channelsAreSaved(host);
}

// lou: close() does not say when it failed, and the list is as long as the old one, so it is read again.
bool DataStore::channelsAreSaved(DataStoreHost* host) {
  File file = openRead(_getContactsChannelsFS(), "/channels2");
  if (!file) return false;
  bool same = true;
  ChannelDetails ch;
  uint8_t rec[68], i = 0;
  while (same && host->getChannelForSave(i, ch)) {
    same = file.read(rec, sizeof(rec)) == sizeof(rec) && memcmp(&rec[4], ch.name, 32) == 0 && memcmp(&rec[36], ch.channel.secret, 32) == 0;
    i++;
  }
  same = same && file.size() == i * sizeof(rec);
  file.close();
  return same;
}

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)

#define MAX_ADVERT_PKT_LEN   (2 + 32 + PUB_KEY_SIZE + 4 + SIGNATURE_SIZE + MAX_ADVERT_DATA_SIZE)

struct BlobRec {
  uint32_t timestamp;
  uint8_t  key[7];
  uint8_t  len;
  uint8_t  data[MAX_ADVERT_PKT_LEN];
};

void DataStore::checkAdvBlobFile() {
  if (!_getContactsChannelsFS()->exists("/adv_blobs")) {
    // lou: under its name when it is whole, or a power cut here leaves a short file for good
    makeWhole(*_getContactsChannelsFS(), "/adv_blobs", "/new.tmp", FILE_O_READ, FILE_O_WRITE, [](File& file) -> int32_t {
      BlobRec zeroes;
      memset(&zeroes, 0, sizeof(zeroes));
      for (int i = 0; i < MAX_BLOBRECS; i++) {     // pre-allocate to fixed size
        if (file.write((uint8_t *) &zeroes, sizeof(zeroes)) != sizeof(zeroes)) return -1;
      }
      return MAX_BLOBRECS * sizeof(zeroes);
    });
  }
}

void DataStore::migrateToSecondaryFS() {
  // migrate old adv_blobs, contacts3 and channels2 files to secondary FS if they don't already exist
  if (!_fsExtra->exists("/adv_blobs")) {
    if (_fs->exists("/adv_blobs")) {
    File oldAdvBlobs = openRead(_fs, "/adv_blobs");
    File newAdvBlobs = openWrite(_fsExtra, "/adv_blobs");

    if (oldAdvBlobs && newAdvBlobs) {
      BlobRec rec;
      size_t count = 0;

      // Copy 20 BlobRecs from old to new
      while (count < 20 && oldAdvBlobs.read((uint8_t *)&rec, sizeof(rec)) == sizeof(rec)) {
        newAdvBlobs.seek(count * sizeof(BlobRec));
        newAdvBlobs.write((uint8_t *)&rec, sizeof(rec));
        count++;
      }
    }
    if (oldAdvBlobs) oldAdvBlobs.close();
    if (newAdvBlobs) newAdvBlobs.close();
    _fs->remove("/adv_blobs");
    }
  }
  bringOver(*_fs, *_fsExtra, "/contacts3", "/new.tmp", FILE_O_READ, FILE_O_WRITE);   // lou: a power cut leaves the old one; removes it when there is a new one
  bringOver(*_fs, *_fsExtra, "/channels2", "/new.tmp", FILE_O_READ, FILE_O_WRITE);   // lou: a power cut leaves the old one; removes it when there is a new one
  // cleanup nodes which have been testing the extra fs, copy _main.id and new_prefs back to primary
  if (_fsExtra->exists("/_main.id")) {
      if (_fs->exists("/_main.id")) {_fs->remove("/_main.id");}
      File oldFile = openRead(_fsExtra, "/_main.id");
      File newFile = openWrite(_fs, "/_main.id");

      if (oldFile && newFile) {
        uint8_t buf[64];
        int n;
        while ((n = oldFile.read(buf, sizeof(buf))) > 0) {
          newFile.write(buf, n);
        }
      }
      if (oldFile) oldFile.close();
      if (newFile) newFile.close();
      _fsExtra->remove("/_main.id");
  }
  if (_fsExtra->exists("/new_prefs")) {
    if (_fs->exists("/new_prefs")) {_fs->remove("/new_prefs");}
      File oldFile = openRead(_fsExtra, "/new_prefs");
      File newFile = openWrite(_fs, "/new_prefs");

      if (oldFile && newFile) {
        uint8_t buf[64];
        int n;
        while ((n = oldFile.read(buf, sizeof(buf))) > 0) {
          newFile.write(buf, n);
        }
      }
      if (oldFile) oldFile.close();
      if (newFile) newFile.close();
      _fsExtra->remove("/new_prefs");
  }
  // remove files from where they should not be anymore
  if (_fs->exists("/adv_blobs")) {
    _fs->remove("/adv_blobs");
  }
  if (_fsExtra->exists("/_main.id")) {
    _fsExtra->remove("/_main.id");
  }
  if (_fsExtra->exists("/new_prefs")) {
    _fsExtra->remove("/new_prefs");
  }
}

uint8_t DataStore::getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) {
  File file = openRead(_getContactsChannelsFS(), "/adv_blobs");
  uint8_t len = 0;  // 0 = not found
  if (file) {
    BlobRec tmp;
    while (file.read((uint8_t *) &tmp, sizeof(tmp)) == sizeof(tmp)) {
      if (memcmp(key, tmp.key, sizeof(tmp.key)) == 0) {  // only match by 7 byte prefix
        len = tmp.len;
        memcpy(dest_buf, tmp.data, len);
        break;
      }
    }
    file.close();
  }
  return len;
}

uint32_t DataStore::advertKeptSecs() const { return ADVERT_PLACE_KEPT_SECS(MAX_BLOBRECS); }

bool DataStore::putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], uint8_t len, bool just_added) {
  if (len < PUB_KEY_SIZE+4+SIGNATURE_SIZE || len > MAX_ADVERT_PKT_LEN) return false;
  checkAdvBlobFile();
  if (!_getContactsChannelsFS()->exists("/adv_blobs")) return false;   // lou: no room for all of it; a short one would stay short
  File file = _getContactsChannelsFS()->open("/adv_blobs", FILE_O_WRITE);
  if (file) {
    uint32_t pos = 0, found_pos = 0;
    uint32_t min_timestamp = 0xFFFFFFFF;
    bool has_place = false;   // lou
    const uint32_t now = _clock->getCurrentTime();

    // search for matching key OR evict by oldest timestamp
    BlobRec tmp;
    file.seek(0);
    while (file.read((uint8_t *) &tmp, sizeof(tmp)) == sizeof(tmp)) {
      if (memcmp(key, tmp.key, sizeof(tmp.key)) == 0) {  // only match by 7 byte prefix
        found_pos = pos;
        has_place = true;
        break;
      }
      if (tmp.timestamp > now) tmp.timestamp = 0;   // lou: the clock was ahead; it would hold its place until then
      if (tmp.timestamp < min_timestamp) {
        min_timestamp = tmp.timestamp;
        found_pos = pos;
      }

      pos += sizeof(tmp);
    }

    // lou: nobody loses a place this soon, but for a contact that was just added
    if (!has_place && !just_added && now - min_timestamp < advertKeptSecs()) {
      file.close();
      return true;
    }

    memcpy(tmp.key, key, sizeof(tmp.key));  // just record 7 byte prefix of key
    memcpy(tmp.data, src_buf, len);
    tmp.len = len;
    tmp.timestamp = _clock->getCurrentTime();

    file.seek(found_pos);
    file.write((uint8_t *) &tmp, sizeof(tmp));

    file.close();
    return true;
  }
  return false; // error
}
bool DataStore::deleteBlobByKey(const uint8_t key[], int key_len) {
  return true; // this is just a stub on NRF52/STM32 platforms
}
#else
inline void makeBlobPath(const uint8_t key[], int key_len, char* path, size_t path_size) {
  char fname[18];
  if (key_len > 8) key_len = 8; // just use first 8 bytes (prefix)
  mesh::Utils::toHex(fname, key, key_len);
  sprintf(path, "/bl/%s", fname);
}

uint8_t DataStore::getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) {
  char path[64];
  makeBlobPath(key, key_len, path, sizeof(path));

  if (_fs->exists(path)) {
    File f = openRead(_fs, path);
    if (f) {
      int len = f.read(dest_buf, 255); // currently MAX 255 byte blob len supported!!
      f.close();
      return len;
    }
  }
  return 0; // not found
}

uint32_t DataStore::advertKeptSecs() const { return ADVERT_KEPT_SECS; }

bool DataStore::putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], uint8_t len, bool just_added) {
  char path[64];
  makeBlobPath(key, key_len, path, sizeof(path));

  File f = openWrite(_fs, path);
  if (f) {
    int n = f.write(src_buf, len);
    f.close();
    if (n == len) return true; // success!

    _fs->remove(path); // blob was only partially written!
  }
  return false; // error
}

bool DataStore::deleteBlobByKey(const uint8_t key[], int key_len) {
  char path[64];
  makeBlobPath(key, key_len, path, sizeof(path));

  _fs->remove(path);
  
  return true; // return true even if file did not exist
}
#endif
