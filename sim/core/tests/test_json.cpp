#include <cmath>
#include <string>

#include "rwsim/core/json.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("JSON parses every value kind") {
  const Json doc = Json::parse(R"( {"a": 1, "b": -2.5, "c": [true, false, null], "d": "x\ny", "e": {}} )");
  REQUIRE(doc.is_object());
  CHECK(doc.at("a").is_int());
  CHECK_EQ(doc.at("a").as_int(), 1);
  CHECK_EQ(doc.at("b").as_double(), -2.5);
  CHECK_EQ(doc.at("c").size(), 3);
  CHECK(doc.at("c").at(0).as_bool());
  CHECK(doc.at("c").at(2).is_null());
  CHECK_EQ(doc.at("d").as_string(), std::string("x\ny"));
  CHECK(doc.at("e").is_object());
  CHECK(doc.find("missing") == nullptr);
  CHECK_THROWS_AS(doc.at("missing"), JsonTypeError);
  CHECK_THROWS_AS(doc.at("d").as_int(), JsonTypeError);
  CHECK_THROWS_AS(doc.at("c").at(3), JsonTypeError);
}

TEST_CASE("JSON dump keeps member order and round-trips") {
  Json doc = Json::object();
  doc.set("name", "Gun_AssaultRifle");
  doc.set("range", 30.9f);
  doc.set("whole", 2.0);
  doc.set("count", 3);
  Json& list = doc.set("list", Json::array());
  list.push_back(1);
  list.push_back("two");
  CHECK_EQ(doc.dump(), std::string(R"({"name":"Gun_AssaultRifle","range":30.9,"whole":2.0,"count":3,"list":[1,"two"]})"));
  const Json again = Json::parse(doc.dump(2));
  CHECK(again == doc);
  CHECK_EQ(again.at("range").as_float(), 30.9f);
  CHECK(again.at("whole").type() == Json::Type::Double);
  doc.set("count", 4);
  CHECK_EQ(doc.at("count").as_int(), 4);
  CHECK_EQ(doc.size(), 5);
}

TEST_CASE("JSON pretty printing indents nested values") {
  Json doc = Json::object();
  doc.set("a", 1);
  Json& b = doc.set("b", Json::array());
  b.push_back(true);
  b.push_back(Json::object());
  CHECK_EQ(doc.dump(2), std::string("{\n  \"a\": 1,\n  \"b\": [\n    true,\n    {}\n  ]\n}"));
}

TEST_CASE("Float members round-trip through text exactly") {
  for (const float f : {0.1f, 30.9f, 1e-7f, 3.4028235e38f, 1.17549435e-38f, -0.0f, 16777216.0f, 0.33333334f}) {
    CHECK_EQ(Json::parse(Json(f).dump()).as_float(), f);
  }
}

TEST_CASE("JSON strings decode escapes to UTF-8 and escape control characters") {
  const Json s = Json::parse(R"("caf\u00e9 \ud83d\ude00 \/")");
  CHECK_EQ(s.as_string(), std::string("caf\xc3\xa9 \xf0\x9f\x98\x80 /"));
  CHECK_EQ(Json(std::string("tab\there\x01")).dump(), std::string(R"("tab\there\u0001")"));
  CHECK_EQ(Json::parse(Json(std::string("q\"b\\")).dump()).as_string(), std::string("q\"b\\"));
}

TEST_CASE("JSON parse errors report line and column") {
  bool threw = false;
  try {
    Json::parse("{\n  \"a\": 1,\n  \"b\" 2\n}");
  } catch (const JsonParseError& e) {
    threw = true;
    CHECK_EQ(e.line(), 3);
    CHECK_EQ(e.column(), 7);
  }
  CHECK(threw);
  CHECK_THROWS_AS(Json::parse("[1, 2"), JsonParseError);
  CHECK_THROWS_AS(Json::parse("01"), JsonParseError);
  CHECK_THROWS_AS(Json::parse("1 2"), JsonParseError);
  CHECK_THROWS_AS(Json::parse("\"\\ud800\""), JsonParseError);
  CHECK_THROWS_AS(Json::parse("nul"), JsonParseError);
  CHECK_THROWS_AS(Json::parse("\"a\tb\""), JsonParseError);
  CHECK_THROWS_AS(Json::parse("1e999"), JsonParseError);
}

TEST_CASE("JSON keeps 64-bit integers exact") {
  CHECK_EQ(Json::parse("9007199254740993").as_int64(), 9007199254740993LL);
  CHECK(Json::parse("18446744073709551616").type() == Json::Type::Double);
  CHECK_THROWS_AS(Json(std::uint64_t{1} << 63), JsonTypeError);
  CHECK_EQ(Json::parse("3.0").as_int(), 3);
  CHECK_THROWS_AS(Json::parse("3.5").as_int(), JsonTypeError);
  CHECK_THROWS_AS(Json::parse("4294967296").as_int(), JsonTypeError);
  CHECK_THROWS_AS(Json(std::nan("")).dump(), JsonTypeError);
}
