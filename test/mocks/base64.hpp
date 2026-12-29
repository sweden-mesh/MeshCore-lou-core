#pragma once
// decode_base64() of densaugeo/base64, for a whole text with its '=' signs: how many bytes it gave.
#include <stdint.h>
#include <string.h>

static inline unsigned int decode_base64(const unsigned char* text, unsigned int len, unsigned char* out) {
  static const char* signs = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  uint32_t bits = 0;
  unsigned int have = 0, n = 0;
  for (unsigned int i = 0; i < len && text[i] != '='; i++) {
    bits = bits << 6 | (uint32_t)(strchr(signs, text[i]) - signs);
    if ((have += 6) >= 8) out[n++] = bits >> (have -= 8);
  }
  return n;
}
