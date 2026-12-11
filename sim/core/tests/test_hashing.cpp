#include <string>

#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("HashCombineInt matches C# long arithmetic") {
  CHECK_EQ(gen::hash_combine_int(0, 0), -1640531527);
  CHECK_EQ(gen::hash_combine_int(-1, 0), 1640531591);
  CHECK_EQ(gen::hash_offset(0), -1471036434);
  int fired = 0;
  for (int t = 0; t < 250; ++t) fired += gen::is_hash_interval_tick(t, 17, 250) ? 1 : 0;
  CHECK_EQ(fired, 1);
}

TEST_CASE("SHA-256 matches the FIPS 180-2 examples") {
  const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  CHECK_EQ(sha256_hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
  CHECK_EQ(sha256_hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  CHECK_EQ(sha256_hex(two_blocks), std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
  CHECK_EQ(sha256_hex(std::string(1000000, 'a')),
           std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
  Sha256 pieces;
  pieces.update(two_blocks.substr(0, 20));
  pieces.update(two_blocks.substr(20));
  CHECK_EQ(to_hex(pieces.finish()), sha256_hex(two_blocks));
}

TEST_CASE("FNV-1a 64 matches the reference values") {
  CHECK_EQ(fnv1a64(""), 0xcbf29ce484222325ull);
  CHECK_EQ(fnv1a64("a"), 0xaf63dc4c8601ec8cull);
  CHECK_EQ(fnv1a64("foobar"), 0x85944171f73967e8ull);
  Fnv1a64 a;
  a.str("ab");
  a.str("c");
  Fnv1a64 b;
  b.str("a");
  b.str("bc");
  CHECK(a.value() != b.value());
}
