#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// An alarm sent with the radio's own button (L22-C10a): a short click, then press again and hold
// for 5 s. `set sos.button on|off`, `get sos.button`; off by default; saved. What is sent is the
// console's `sos` (helpers/SosMessage.h), with its limit of one a minute.
//
// The screen has its own use for the button: clicks, double clicks and a long press. The hold
// becomes an alarm's only when it is longer than any click: at SOS_BUTTON_ARM_MILLIS the caller is
// told to make the screen forget the press, before the screen's own long press (1 s, 3 s in
// companion-orig). A press shorter than that, and a long press with no click before it, are the
// screen's as always.
//
// While the press is the alarm's the screen counts down, "SOS in 4" to "SOS in 1", and says "SOS
// stopped" when the button is let go before the end (L22-C10d). An e-paper screen does not count:
// each of its refreshes is time the button is not looked at, so the hold would grow longer.
//
// Pure; pinned by test/test_sos_button.

#define SOS_BUTTON_DEBOUNCE_MILLIS  30UL     // a bouncing contact must not pass for the click
#define SOS_BUTTON_CLICK_MILLIS     500UL    // the first press is a click up to here
#define SOS_BUTTON_GAP_MILLIS       280UL    // click to press: MomentaryButton's double-click window
#define SOS_BUTTON_ARM_MILLIS       800UL    // held this long: the press is the alarm's, the beeps begin
#define SOS_BUTTON_HOLD_MILLIS      5000UL
#define SOS_BUTTON_BLIND_MILLIS     500UL    // not looked at for longer (a screen refresh): not counted as held

enum SosButtonStep {
  SOS_BUTTON_NOTHING = 0,
  SOS_BUTTON_ARM,    // beep, and make the screen forget this press
  SOS_BUTTON_BEEP,
  SOS_BUTTON_SEND
};

// Between two beeps: shorter the longer it was held, 570 ms at first, 150 ms at the end.
static inline uint32_t sosButtonBeepGap(uint32_t held) {
  return held >= SOS_BUTTON_HOLD_MILLIS ? 150 : 650 - held / 10;
}

class SosButton {
  enum State { IDLE, CLICK, GAP, HOLD, DONE };
  State _state = IDLE;
  bool _raw = false, _down = false, _armed = false;
  uint32_t _gap;         // the longest pause between the click and the press
  uint32_t _edge = 0;    // when _raw last changed
  uint32_t _since = 0;   // when the present press or pause began
  uint32_t _seen = 0;    // the last update
  uint32_t _blind = 0;   // of the hold, the time the button was not looked at
  uint32_t _beep = 0;    // when the next beep is due
  int _shown = 0;        // the seconds last given to the screen
  int _count = 0;        // what the screen has not taken yet, see takeCount()

  void stopped() {
    if (_state == HOLD && _armed) _count = -1;
  }

  void changed() {
    uint32_t lasted = _edge - _since;
    if (_down) {
      _state = _state == GAP && lasted <= _gap ? HOLD : CLICK;
      _armed = false;
      _blind = 0;
    } else {
      stopped();
      _state = (_state == CLICK || _state == HOLD) && lasted <= SOS_BUTTON_CLICK_MILLIS ? GAP : IDLE;
    }
    _since = _edge;
  }

  void countDown(uint32_t held) {
    int left = (int)((SOS_BUTTON_HOLD_MILLIS - held + 999) / 1000);
    if (left > 4) left = 4;   // the first is shown at 0.8 s
    if (left != _shown) _count = _shown = left;
  }

public:
  explicit SosButton(uint32_t gap_millis = SOS_BUTTON_GAP_MILLIS) : _gap(gap_millis) {}

  // Every loop, with the button's level. All times are right across the millis() wrap.
  SosButtonStep update(uint32_t now, bool pressed, bool enabled) {
    uint32_t unseen = now - _seen;
    _seen = now;
    if (!enabled) {
      stopped();
      _state = IDLE;
      _raw = _down = false;
      return SOS_BUTTON_NOTHING;
    }
    if (pressed != _raw) {
      _raw = pressed;
      _edge = now;
    }
    if (_raw != _down && now - _edge >= SOS_BUTTON_DEBOUNCE_MILLIS) {
      _down = _raw;
      changed();
    }
    if (_state != HOLD || !_raw) return SOS_BUTTON_NOTHING;
    if (unseen > SOS_BUTTON_BLIND_MILLIS) _blind += unseen;
    uint32_t held = now - _since - _blind;
    if (held >= SOS_BUTTON_HOLD_MILLIS) {
      _state = DONE;   // once: nothing more until the button is released
      return SOS_BUTTON_SEND;
    }
    if (!_armed) {
      if (now - _since < SOS_BUTTON_ARM_MILLIS) return SOS_BUTTON_NOTHING;
      _armed = true;
      _shown = 0;
      _beep = now + sosButtonBeepGap(held);
      countDown(held);
      return SOS_BUTTON_ARM;
    }
    countDown(held);
    if ((int32_t)(now - _beep) < 0) return SOS_BUTTON_NOTHING;
    _beep = now + sosButtonBeepGap(held);
    return SOS_BUTTON_BEEP;
  }

  // True from the moment the press is the alarm's until it is sent or let go.
  bool counting() const { return _state == HOLD && _armed; }

  // After update(), what is new for the screen, once: the seconds left, -1 when the button was let
  // go before the end, 0 for nothing.
  int takeCount() {
    int count = _count;
    _count = 0;
    return count;
  }
};

// A save stops the loop, for seconds on an nRF52. In the middle of the gesture it would hide a click
// or stretch the pause: the hold becomes a long press, and companion-orig switches the radio off
// instead of sending the alarm. So the saves that start on their own wait while the button is in use:
// from a press until a second after the last one, longer than any pause in the gesture. But for 10 s
// at most: then it is stuck or in a pocket, or somebody walks through the menu, and saves go on until
// it has been left alone for a second. The gesture takes 6.
#define SOS_BUTTON_USE_MILLIS    1000UL
#define SOS_BUTTON_STUCK_MILLIS  10000UL

class SosButtonUse {
  uint32_t _since = 0;   // when the button came into use
  uint32_t _last = 0;    // when a button was last seen pressed
public:
  // Every loop, for each button. [pressed]: false also while the alarm by button is off.
  void seen(uint32_t now, bool pressed) {
    if (!pressed) return;
    if (now - _last >= SOS_BUTTON_USE_MILLIS) _since = now;
    _last = now;
  }
  bool busy(uint32_t now) const {
    return now - _last < SOS_BUTTON_USE_MILLIS && _last - _since < SOS_BUTTON_STUCK_MILLIS;
  }
};

// The line on the screen. [result]: 0 sent, more than 0 the seconds to wait, less than 0 not sent.
static inline void sosButtonText(int result, char* out, size_t max_len) {
  if (result > 0) snprintf(out, max_len, "SOS: wait %d s", result);
  else snprintf(out, max_len, "%s", result == 0 ? "SOS sent" : "SOS not sent");
}

// The line while the button is held: takeCount()'s seconds, or that nothing was sent.
static inline void sosButtonCountText(int count, char* out, size_t max_len) {
  if (count > 0) snprintf(out, max_len, "SOS in %d", count);
  else snprintf(out, max_len, "SOS stopped");
}

// "on" or "off" as the setting's value: 1 or 0, and -1 for anything else.
static inline int sosButtonParse(const char* value) {
  if (strcmp(value, "on") == 0) return 1;
  if (strcmp(value, "off") == 0) return 0;
  return -1;
}
