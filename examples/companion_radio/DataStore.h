#pragma once

#include <helpers/IdentityStore.h>
#include <helpers/ContactInfo.h>
#include <helpers/ChannelDetails.h>
#include <helpers/CompanionNodePrefs.h>
#include <helpers/OwnAdvertTime.h>

class DataStoreHost {
public:
  virtual bool onContactLoaded(const ContactInfo& contact) =0;
  virtual bool hasContact(const uint8_t* pub_key) =0;   // lou
  virtual bool getContactForSave(uint32_t idx, ContactInfo& contact) =0;
  virtual bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) =0;
  virtual bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) =0;
};

class DataStore {
  FILESYSTEM* _fs;
  FILESYSTEM* _fsExtra;
  mesh::RTCClock* _clock;
  IdentityStore identity_store;
  bool _prefs_loaded_ok = false;
  uint8_t _unread_contacts = 0;   // lou: a bit for each file of contacts that is there and could not be opened

  void loadPrefsInt(const char *filename, NodePrefs& prefs);
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  void checkAdvBlobFile();
#endif

public:
  DataStore(FILESYSTEM& fs, mesh::RTCClock& clock);
  DataStore(FILESYSTEM& fs, FILESYSTEM& fsExtra, mesh::RTCClock& clock);
  void begin();
  bool formatFileSystem();
  FILESYSTEM* getPrimaryFS() const { return _fs; }
  FILESYSTEM* getSecondaryFS() const { return _fsExtra; }
  bool loadMainIdentity(mesh::LocalIdentity &identity);
  bool saveMainIdentity(const mesh::LocalIdentity &identity);
  // lou: the second copy of the key and of the settings (helpers/TwoCopies.h)
  bool loadBackupIdentity(mesh::LocalIdentity &identity);
  bool saveBackupIdentity(const mesh::LocalIdentity &identity);
  bool prefsLoadedOk() const { return _prefs_loaded_ok; }   // /prefs.json was there and read to its end
  bool loadBackupPrefs(NodePrefs& prefs);
  bool prefsCopiesAlike();
  bool prefsHaveLouKeys(bool backup);   // lou-22: the file holds lou's own settings (stock drops them)
  bool copyPrefs(bool to_backup);
  void loadPrefs(NodePrefs& prefs);
  bool savePrefs(NodePrefs& prefs);
  void loadContacts(DataStoreHost* host, uint8_t which = 0xFF);   // lou: which, a bit for each file
  bool saveContacts(DataStoreHost* host, bool (*filter)(const ContactInfo& c) = NULL, bool* times_left = NULL);   // lou: times_left, see ContactFiles.h
  void removeContactParts();   // lou: what the list has beside /contacts3 (helpers/ContactFiles.h)
  uint32_t loadAdvertTime();             // lou: of the radio's own last advert, 0 when none is known (helpers/OwnAdvertTime.h)
  bool saveAdvertTime(uint32_t time);    // lou: before that advert is sent
  void loadChannels(DataStoreHost* host);
  bool saveChannels(DataStoreHost* host);   // lou: false when the list is not in the storage
  void migrateToSecondaryFS();
  uint8_t getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]);
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], uint8_t len, bool just_added = false);   // lou: just_added
  uint32_t advertKeptSecs() const;   // lou: how old a kept advert gets before the same one is written again
  bool deleteBlobByKey(const uint8_t key[], int key_len);
  File openRead(const char* filename);
  File openForWrite(const char* filename);   // lou: the file of waiting messages (helpers/WaitingMessages.h)
  File openRead(FILESYSTEM* fs, const char* filename);
  bool removeFile(const char* filename);
  bool removeFile(FILESYSTEM* fs, const char* filename);
  uint32_t getStorageUsedKb() const;
  uint32_t getStorageTotalKb() const;

private:
  OwnAdvertTime ownAdvert();             // lou
  bool channelsAreSaved(DataStoreHost* host);   // lou
  FILESYSTEM* _getContactsChannelsFS() const { if (_fsExtra) return _fsExtra; return _fs;};
};
