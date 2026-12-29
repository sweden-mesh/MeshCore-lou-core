#pragma once
// The nRF52 core's file system as far as the companion's DataStore uses it, in memory. As in littlefs 1.7: a file that is written
// shows its new contents when it is closed, a failed write leaves the old ones, and close() does not say that it failed.
// Each step that changes the storage can be the last one before the power goes ([cut_at]).
#include <map>
#include <string>
#include "Stream.h"

typedef int32_t lfs_ssize_t;
typedef uint32_t lfs_size_t;
typedef uint32_t lfs_block_t;
struct lfs_config { uint32_t block_size, block_count; };
struct lfs_t { lfs_config* cfg; class Adafruit_LittleFS* fs; };
#define LFS_ERR_CORRUPT (-52)

struct PowerCut {};

// littlefs 1.7 damages a file that is cut to such a length (lfs_file_truncate takes the block after the last one). Block i begins
// with a pointer for each time that 2 divides i, and one more (lfs_ctz_index).
static inline bool endsABlock(uint32_t block, uint32_t size) {
  uint32_t end = block;
  for (uint32_t i = 1; end < size; i++) end += block - 4 * (__builtin_ctz(i) + 1);
  return end == size;
}

class Adafruit_LittleFS {
  lfs_config _config{128, 800};
  lfs_t _lfs{&_config, this};
public:
  std::map<std::string, std::string> files;
  int step = 0, cut_at = 0;       // steps count from 1
  int opened = 0, most_open = 0;
  std::string no_memory_for;      // this file can't be opened
  std::string no_memory_once;     // nor this one, the first time
  std::string no_memory_to_write; // it can be opened for reading only
  std::string no_memory_to_read;  // and this one for writing only
  int cannot_make = 0;            // so many times there is no room for a new name
  std::string deaf;               // what is written to this file is lost at close()
  std::string unreadable;         // reading this file fails from byte [unreadable_at] on
  uint32_t unreadable_at = 0;
  std::string last_written;
  std::map<std::string, int> written;   // how often each file was

  void change() { if (++step == cut_at) throw PowerCut(); }
  uint32_t used() const { uint32_t n = 4; for (const auto& f : files) n += blocks(f.second.size()); return n; }
  uint32_t blocks(size_t bytes) const { return bytes / (_config.block_size - 8) + (bytes > 0); }
  void size(uint32_t blocks) { _config.block_count = blocks; }

  inline class AdafruitFile open(const char* name, uint8_t mode);
  bool exists(const char* name) { return files.count(name) != 0; }
  bool remove(const char* name) { if (!exists(name)) return false; change(); files.erase(name); return true; }
  bool rename(const char* from, const char* to) { if (!exists(from)) return false; change(); files[to] = files[from]; files.erase(from); return true; }
  bool mkdir(const char*) { return true; }
  bool format() { files.clear(); return true; }
  lfs_t* _getFS() { return &_lfs; }
};

static inline int lfs_traverse(lfs_t* lfs, int (*cb)(void*, lfs_block_t), void* p) {
  for (uint32_t i = 0; i < lfs->fs->used(); i++) if (int err = cb(p, i)) return err;
  return 0;
}

class AdafruitFile : public Stream {
  Adafruit_LittleFS* _fs = nullptr;
  std::string _name, _now;
  uint32_t _pos = 0;
  bool _writes = false, _changed = false, _failed = false;
public:
  AdafruitFile() {}
  AdafruitFile(Adafruit_LittleFS* fs, const char* name, bool writes) : _fs(fs), _name(name), _now(fs->files[name]), _pos(writes ? _now.size() : 0), _writes(writes) {
    if (++fs->opened > fs->most_open) fs->most_open = fs->opened;
  }
  explicit operator bool() const { return _fs != nullptr; }
  uint32_t size() const { return _now.size(); }
  bool seek(uint32_t pos) { _pos = pos; return true; }
  bool truncate(uint32_t size) {
    if (!_writes) return false;
    if (size > 0 && size < _now.size() && endsABlock(_fs->_getFS()->cfg->block_size, size)) _now.assign(_now.size(), '?');
    _now.resize(size);
    return _changed = true;
  }
  int available() override { return _now.size() - _pos; }
  int read() override { uint8_t b; return read(&b, 1) == 1 ? b : -1; }
  int read(void* to, uint16_t n) {
    if (_name == _fs->unreadable && _pos + n > _fs->unreadable_at) return -5;
    if (_pos >= _now.size()) return 0;
    if (n > _now.size() - _pos) n = _now.size() - _pos;
    memcpy(to, &_now[_pos], n);
    _pos += n;
    return n;
  }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* from, size_t n) override {
    if (!_writes || _failed) return 0;
    if (_fs->used() + _fs->blocks(_pos + n) > _fs->_getFS()->cfg->block_count) { _failed = true; return 0; }   // beside the old one
    if (_now.size() < _pos + n) _now.resize(_pos + n);
    memcpy(&_now[_pos], from, n);
    _pos += n;
    return _changed = true, n;
  }
  void close() {
    if (!_fs) return;
    Adafruit_LittleFS* fs = _fs;
    _fs = nullptr;
    fs->opened--;
    if (!_changed || _failed) return;
    fs->change();
    fs->written[_name]++;
    if (_name != fs->deaf) fs->files[_name] = _now;
  }
};

inline AdafruitFile Adafruit_LittleFS::open(const char* name, uint8_t mode) {
  if (no_memory_once == name) { no_memory_once = ""; return AdafruitFile(); }
  if (no_memory_for == name || (mode != 0 && no_memory_to_write == name) || (mode == 0 && no_memory_to_read == name) || (mode == 0 && !exists(name))) return AdafruitFile();
  if (!exists(name)) {
    if (cannot_make > 0) { cannot_make--; return AdafruitFile(); }
    change();
    files[name];
  }
  return AdafruitFile(this, name, mode != 0);
}

namespace Adafruit_LittleFS_Namespace {
  typedef AdafruitFile File;
  enum { FILE_O_READ = 0, FILE_O_WRITE = 1 };
}
