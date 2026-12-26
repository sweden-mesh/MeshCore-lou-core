#pragma once
#include <stdint.h>

// Which of several app connections a companion talks to (lou-22): one at a time, and the newest
// takes over. Pure, so the host suite pins it (test/test_serial_takeover); MultiSerialInterface
// feeds it and obeys it when LOU_COMPANION is defined.
//
// A connection becomes the active one when it delivers a frame, or when it is of a kind that
// knows its own state (Bluetooth, Wi-Fi, Ethernet) and goes from not connected to connected. It
// stops being active when another takes over, or when it knows that it disconnected. A serial
// port cannot know: it stays active until another connection takes over.
//
// The side that takes over was not told of the messages that came while the other had the radio
// (lou-25): takenOver() says so once, after its first frame, and tellOfWaiting() decides.
#ifndef SERIAL_TAKEOVER_MAX
  #define SERIAL_TAKEOVER_MAX 6
#endif

class SerialTakeover {
  int8_t _active = -1;
  int8_t _last = -1;       // the latest one that was active, kept while nobody is there
  bool _taken_over = false;
  bool _was_connected[SERIAL_TAKEOVER_MAX] = {};
  void activate(int slot) {
    if (_last >= 0 && _last != slot) _taken_over = true;
    _active = _last = slot;
  }
public:
  // The slot written to and reported as the connection, or -1 while no app is there.
  int active() const { return _active; }
  bool isActive(int slot) const { return slot >= 0 && slot == _active; }

  // Once per loop for every slot in use. [knows]: the connection can tell whether a peer is there.
  void seen(int slot, bool knows, bool connected) {
    if (slot < 0 || slot >= SERIAL_TAKEOVER_MAX || !knows) return;
    if (connected && !_was_connected[slot]) activate(slot);
    if (!connected && _was_connected[slot] && _active == slot) _active = -1;
    _was_connected[slot] = connected;
  }

  // A frame arrived on [slot]: whoever talks is the one talked to.
  void frameFrom(int slot) {
    if (slot >= 0 && slot < SERIAL_TAKEOVER_MAX) activate(slot);
  }

  // True once after the radio went from one connection to another. The same one coming back, or the
  // first one after a start, is no takeover: an app asks for its messages when it connects.
  bool takenOver() {
    bool t = _taken_over;
    _taken_over = false;
    return t;
  }

  // The slot was removed or switched off.
  void gone(int slot) {
    if (slot < 0 || slot >= SERIAL_TAKEOVER_MAX) return;
    _was_connected[slot] = false;
    if (_active == slot) _active = -1;
  }
};

// Whether to send "message waiting" after a frame was answered.
inline bool tellOfWaiting(bool taken_over, int waiting) { return taken_over && waiting > 0; }
