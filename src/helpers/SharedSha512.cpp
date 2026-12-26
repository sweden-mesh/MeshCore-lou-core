// The ed25519 library's SHA-512, done by the Crypto library's, which verifying a signature brings in anyway. An
// image then holds one SHA-512 and not two, about 3.6 KB less. For boards short of flash (platformio.ini, stm32_base).
#ifdef ED25519_SHARED_SHA512

// Brings SHA512.h from its own folder. Asked for here, a file system that ignores case finds lib/ed25519/sha512.h.
#include <Ed25519.h>
#include <new>

// By this path: a file system that ignores case takes "sha512.h" for the Crypto library's file.
extern "C" {
#include "../../lib/ed25519/sha512.h"
}

static_assert(sizeof(SHA512) <= sizeof(sha512_context), "sha512_context is too small for the Crypto library's object");
static_assert(alignof(SHA512) <= alignof(sha512_context), "sha512_context is not aligned for the Crypto library's object");

// As lib/ed25519 uses it: init before every hash, nothing after final.
static SHA512* hashIn(sha512_context* md) {
  return reinterpret_cast<SHA512*>(md->object);
}

extern "C" int sha512_init(sha512_context* md) {
  new (md->object) SHA512();
  return 0;
}

extern "C" int sha512_update(sha512_context* md, const unsigned char* in, size_t inlen) {
  hashIn(md)->update(in, inlen);
  return 0;
}

extern "C" int sha512_final(sha512_context* md, unsigned char* out) {
  hashIn(md)->finalize(out, SHA512::HASH_SIZE);
  hashIn(md)->~SHA512();  // wipes what is left of the key or the message
  return 0;
}

extern "C" int sha512(const unsigned char* message, size_t message_len, unsigned char* out) {
  sha512_context md;
  sha512_init(&md);
  sha512_update(&md, message, message_len);
  return sha512_final(&md, out);
}

#endif
