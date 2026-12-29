#pragma once
#include <stdint.h>
#include <string.h>
#include "RtcBackup.h"

// lou: the time stamp of the radio's own last advert, kept over a loss of power.
//
// Others take an advert only when its stamp is later than that of the one before. A radio whose clock stops with the power
// starts at the newest time it has for a contact, which can be older than its own last advert: nobody then takes
// its adverts until the clock has passed that time again. So the stamp is on the flash before the advert is sent.
//
// Two files, written in turn, each with a number and a check word: a power cut damages at most the one being written,
// and the other holds the advert before it. The one that is being written has not been sent yet.
#define OWN_ADVERT_RECORD_SIZE   12
static const char* const OWN_ADVERT_FILES[2] = { "/adv_time0", "/adv_time1" };

struct OwnAdvertTime {
  uint32_t time = 0, number = 0;     // number 0: none is known

  static uint32_t checkOf(uint32_t time, uint32_t number) { return rtcBackupCheckOf(time) + number * 0x9E3779B1UL; }

  // The higher number is the later one. The stamps don't tell: a clock that ran ahead may have been set back since.
  void take(const uint8_t rec[OWN_ADVERT_RECORD_SIZE]) {
    uint32_t v[3];
    memcpy(v, rec, sizeof(v));
    if (v[1] > number && v[2] == checkOf(v[0], v[1])) { time = v[0]; number = v[1]; }
  }

  // Fills in the record for an advert at [t]. Returns the file it goes to.
  const char* next(uint32_t t, uint8_t rec[OWN_ADVERT_RECORD_SIZE]) const {
    const uint32_t v[3] = { t, number + 1, checkOf(t, number + 1) };
    memcpy(rec, v, sizeof(v));
    return OWN_ADVERT_FILES[v[1] & 1];
  }
};
