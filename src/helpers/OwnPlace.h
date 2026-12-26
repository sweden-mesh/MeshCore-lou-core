#pragma once

// The place the owner saved, kept through a trip with the GPS on (lou-25, L25-6). Pure; pinned by
// test/test_position_rounding.
//
// MeshCore writes the place it has now, the GPS's when that runs, over the saved one whenever any
// setting is saved. A radio with a place set by its owner then starts, or adverts with the GPS off
// after a restart, from wherever it was that day. So a place the owner has set stays until the
// owner sets another. One that was never set is still the last one known, as in MeshCore.

// Is the saved place the owner's own, now that an app has set one? 0, 0 is how an app takes the
// place away. An app that saves its whole page sends back what the radio told it: with the GPS on
// that is the GPS's place, and nobody chose it. Compared in millionths of a degree, as sent.
static inline bool ownPlaceAfterSet(bool own, long lat_e6, long lon_e6, bool gps_on, double now_lat, double now_lon) {
  if (lat_e6 == 0 && lon_e6 == 0) return false;
  double off_lat = lat_e6 - now_lat * 1E6, off_lon = lon_e6 - now_lon * 1E6;
  bool echoed = off_lat > -2 && off_lat < 2 && off_lon > -2 && off_lon < 2;
  return (gps_on && echoed) ? own : true;
}

// The place to save with the settings: the radio's present one, unless the owner has set their own.
static inline void placeToSave(bool own, double now_lat, double now_lon, double* saved_lat, double* saved_lon) {
  if (own) return;
  *saved_lat = now_lat;
  *saved_lon = now_lon;
}
