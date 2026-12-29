#pragma once
#include <stdint.h>

// The place the owner saved, kept through a trip with the GPS on (lou-25, L25-6). Pure; pinned by
// test/test_position_rounding.
//
// MeshCore writes the place it has now, the GPS's when that runs, over the saved one whenever any
// setting is saved. A radio with a place set by its owner then starts, or adverts with the GPS off
// after a restart, from wherever it was that day. So a place the owner has set stays until the
// owner sets another. One that was never set is still the last one known, as in MeshCore.

// Is a place an app sets only the one the radio told it? An app that saves its whole page sends that
// back. With the GPS on it is the GPS's place, now or when the page was opened, and nobody chose it: it
// changes nothing. With the GPS off the owner agrees to it. In millionths of a degree, as sent.
static inline bool placeIsEcho(long lat_e6, long lon_e6, bool gps_on, double now_lat, double now_lon, long told_lat_e6, long told_lon_e6) {
  if (!gps_on || (lat_e6 == 0 && lon_e6 == 0)) return false;
  if (lat_e6 == told_lat_e6 && lon_e6 == told_lon_e6) return true;
  double off_lat = lat_e6 - now_lat * 1E6, off_lon = lon_e6 - now_lon * 1E6;
  return off_lat > -2 && off_lat < 2 && off_lon > -2 && off_lon < 2;
}

// The owner has set a place: it is saved as theirs, and it is what the app knows from now on. 0, 0 is how
// an app takes the place away.
static inline void ownPlaceSet(long lat_e6, long lon_e6, uint8_t* own, double* saved_lat, double* saved_lon,
                               int32_t* told_lat_e6, int32_t* told_lon_e6) {
  *told_lat_e6 = (int32_t)lat_e6;
  *told_lon_e6 = (int32_t)lon_e6;
  *own = (lat_e6 != 0 || lon_e6 != 0) ? 1 : 0;
  *saved_lat = lat_e6 / 1E6;
  *saved_lon = lon_e6 / 1E6;
}

// Back from a firmware that does not know the owner's mark (stock MeshCore): the mark is taken from lou's
// second copy, but the other firmware may have put its GPS place there. Then it is not the owner's.
static inline uint8_t ownPlaceStill(uint8_t copy_own, double lat, double lon, double copy_lat, double copy_lon) {
  return copy_own && lat == copy_lat && lon == copy_lon ? 1 : 0;
}

// The place to save with the settings: the radio's present one, unless the owner has set their own.
static inline void placeToSave(bool own, double now_lat, double now_lon, double* saved_lat, double* saved_lon) {
  if (own) return;
  *saved_lat = now_lat;
  *saved_lon = now_lon;
}
