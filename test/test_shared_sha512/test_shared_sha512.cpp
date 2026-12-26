// The ed25519 library signs with the Crypto library's SHA-512 on boards short of flash
// (src/helpers/SharedSha512.cpp). A signature or a key made there has to be the one every other board makes.

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

extern "C" {
#include "../../lib/ed25519/ed_25519.h"
#include "../../lib/ed25519/sha512.h"
}

// The library's own SHA-512 beside it, under other names.
namespace own {
#undef SHA512_H
#undef ED25519_SHARED_SHA512
#define sha512_context_ own_context_
#include "../../lib/ed25519/sha512.h"
#include "../../lib/ed25519/sha512.c"
#undef sha512_context_
}

using Bytes = std::vector<unsigned char>;

static Bytes message(size_t length) {
  Bytes text;
  text.reserve(length + 1);  // so an empty one has an address too: the library's own refuses a null one
  text.resize(length);
  for (size_t i = 0; i < length; i++) text[i] = static_cast<unsigned char>(i * 37 + (i >> 8) * 11 + 5);
  return text;
}

static Bytes ownHash(const Bytes& text) {
  Bytes hash(64);
  own::sha512(text.data(), text.size(), hash.data());
  return hash;
}

TEST(SharedSha512, KnownAnswer) {
  // FIPS 180-4's example, "abc".
  const unsigned char want[64] = {
      0xdd, 0xaf, 0x35, 0xa1, 0x93, 0x61, 0x7a, 0xba, 0xcc, 0x41, 0x73, 0x49, 0xae, 0x20, 0x41, 0x31,
      0x12, 0xe6, 0xfa, 0x4e, 0x89, 0xa9, 0x7e, 0xa2, 0x0a, 0x9e, 0xee, 0xe6, 0x4b, 0x55, 0xd3, 0x9a,
      0x21, 0x92, 0x99, 0x2a, 0x27, 0x4f, 0xc1, 0xa8, 0x36, 0xba, 0x3c, 0x23, 0xa3, 0xfe, 0xeb, 0xbd,
      0x45, 0x4d, 0x44, 0x23, 0x64, 0x3c, 0xe8, 0x0e, 0x2a, 0x9a, 0xc9, 0x4f, 0xa5, 0x4c, 0xa4, 0x9f};
  unsigned char hash[64];
  ASSERT_EQ(0, sha512(reinterpret_cast<const unsigned char*>("abc"), 3, hash));
  EXPECT_EQ(0, memcmp(want, hash, sizeof(want)));
}

TEST(SharedSha512, EveryLengthUpToThreeBlocksGivesTheLibrarysOwnHash) {
  for (size_t length = 0; length <= 400; length++) {
    const Bytes text = message(length);
    Bytes hash(64);
    ASSERT_EQ(0, sha512(text.data(), text.size(), hash.data()));
    ASSERT_EQ(ownHash(text), hash) << length << " bytes";
  }
  const Bytes text = message(70000);  // longer than 16 bits count
  Bytes hash(64);
  ASSERT_EQ(0, sha512(text.data(), text.size(), hash.data()));
  EXPECT_EQ(ownHash(text), hash);
}

// Signing hashes half of the private key first: what the hash was made from may not stay on the stack.
TEST(SharedSha512, TheContextIsWipedAfterTheHash) {
  const Bytes text = message(100);
  sha512_context md;
  memset(&md, 0, sizeof(md));
  unsigned char hash[64];
  sha512_init(&md);
  ASSERT_EQ(0, sha512_update(&md, text.data(), text.size()));
  sha512_final(&md, hash);
  const unsigned char* left = reinterpret_cast<const unsigned char*>(&md);
  size_t kept = 0;
  for (size_t i = 0; i < sizeof(md); i++) kept += left[i] != 0;
  EXPECT_LE(kept, sizeof(void*));  // the object's own pointer to its class
}

TEST(SharedSha512, InPartsAsSigningDoesIt) {
  const Bytes text = message(300);
  for (size_t first = 0; first <= 140; first++) {
    for (size_t second : {size_t(0), size_t(1), size_t(32), size_t(127), size_t(128)}) {
      sha512_context md;
      Bytes hash(64);
      sha512_init(&md);
      sha512_update(&md, text.data(), first);
      sha512_update(&md, text.data() + first, second);
      sha512_update(&md, text.data() + first + second, text.size() - first - second);
      sha512_final(&md, hash.data());
      ASSERT_EQ(ownHash(text), hash) << first << " + " << second;
    }
  }
}

TEST(SharedSha512, AContextIsUsedAgainAfterAHash) {
  const Bytes text = message(77);
  sha512_context md;
  for (int round = 0; round < 3; round++) {  // signing hashes twice with one context
    Bytes hash(64);
    sha512_init(&md);
    sha512_update(&md, text.data(), text.size());
    sha512_final(&md, hash.data());
    ASSERT_EQ(ownHash(text), hash);
  }
}

// RFC 8032, 7.1, test 3: the key from the seed, the signature, and that it verifies.
TEST(SharedSha512, KeysAndSignaturesAreTheStandards) {
  const unsigned char seed[32] = {0xc5, 0xaa, 0x8d, 0xf4, 0x3f, 0x9f, 0x83, 0x7b, 0xed, 0xb7, 0x44, 0x2f, 0x31, 0xdc, 0xb7, 0xb1,
                                  0x66, 0xd3, 0x85, 0x35, 0x07, 0x6f, 0x09, 0x4b, 0x85, 0xce, 0x3a, 0x2e, 0x0b, 0x44, 0x58, 0xf7};
  const unsigned char pub[32] = {0xfc, 0x51, 0xcd, 0x8e, 0x62, 0x18, 0xa1, 0xa3, 0x8d, 0xa4, 0x7e, 0xd0, 0x02, 0x30, 0xf0, 0x58,
                                 0x08, 0x16, 0xed, 0x13, 0xba, 0x33, 0x03, 0xac, 0x5d, 0xeb, 0x91, 0x15, 0x48, 0x90, 0x80, 0x25};
  const unsigned char want[64] = {0x62, 0x91, 0xd6, 0x57, 0xde, 0xec, 0x24, 0x02, 0x48, 0x27, 0xe6, 0x9c, 0x3a, 0xbe, 0x01, 0xa3,
                                  0x0c, 0xe5, 0x48, 0xa2, 0x84, 0x74, 0x3a, 0x44, 0x5e, 0x36, 0x80, 0xd7, 0xdb, 0x5a, 0xc3, 0xac,
                                  0x18, 0xff, 0x9b, 0x53, 0x8d, 0x16, 0xf2, 0x90, 0xae, 0x67, 0xf7, 0x60, 0x98, 0x4d, 0xc6, 0x59,
                                  0x4a, 0x7c, 0x15, 0xe9, 0x71, 0x6e, 0xd2, 0x8d, 0xc0, 0x27, 0xbe, 0xce, 0xea, 0x1e, 0xc4, 0x0a};
  const unsigned char text[2] = {0xaf, 0x82};
  unsigned char made_pub[32], made_prv[64], signature[64];
  ed25519_create_keypair(made_pub, made_prv, seed);
  EXPECT_EQ(0, memcmp(pub, made_pub, 32));
  ed25519_sign(signature, text, sizeof(text), made_pub, made_prv);
  EXPECT_EQ(0, memcmp(want, signature, 64));
  EXPECT_EQ(1, ed25519_verify(signature, text, sizeof(text), made_pub));
  const unsigned char other[2] = {0xaf, 0x83};
  EXPECT_EQ(0, ed25519_verify(signature, other, sizeof(other), made_pub));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
