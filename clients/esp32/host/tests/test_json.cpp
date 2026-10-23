#include "doctest.h"
#include "fz/json.h"

using fz::json::dump;
using fz::json::parse;
using fz::json::Value;

TEST_CASE("json: scalars keep integers apart from fractions") {
  CHECK(parse("1").value.is_int());
  CHECK(parse("-0").value.is_int());
  CHECK(parse("1.0").value.is_double());
  CHECK(parse("1e2").value.is_double());
  CHECK(parse("9223372036854775807").value.as_int() == INT64_MAX);
  // Too large for 64 bits: a double, not a failure.
  CHECK(parse("9223372036854775808").value.is_double());
  CHECK(parse("true").value.as_bool());
  CHECK(parse("null").value.is_null());
}

TEST_CASE("json: strings and escapes") {
  CHECK(parse(R"("a\"b\\c\/d\n\t")").value.as_string() == "a\"b\\c/d\n\t");
  CHECK(parse(R"("\u00e4")").value.as_string() == "\xC3\xA4");
  CHECK(parse(R"("\ud83d\ude00")").value.as_string() == "\xF0\x9F\x98\x80");
  CHECK(parse("\"\xC3\xA4\"").value.as_string() == "\xC3\xA4");
}

TEST_CASE("json: things JSON does not allow") {
  for (const char* bad :
       {"", " ", "{", "[1,]", "{\"a\":1,}", "01", "+1", "1.", ".5", "1e", "-", "nul", "'a'",
        "{\"a\":1}{", "[1] x", "\"\\x\"", "\"\\ud83d\"", "\"\\ude00\"", "\"\\u12g4\"",
        "{\"a\":1,\"a\":2}", "\"tab\there\"", "{a:1}", "[1 2]", "NaN", "Infinity", "1e999"}) {
    CAPTURE(bad);
    CHECK_FALSE(parse(bad).ok);
  }
}

TEST_CASE("json: nesting depth is limited") {
  std::string deep(70, '[');
  deep += std::string(70, ']');
  CHECK_FALSE(parse(deep).ok);
  std::string fine(50, '[');
  fine += std::string(50, ']');
  CHECK(parse(fine).ok);
}

TEST_CASE("json: an error names the offset") {
  auto result = parse("[1, ?]");
  CHECK_FALSE(result.ok);
  CHECK(result.error.find("offset 4") != std::string::npos);
}

TEST_CASE("json: objects keep order and find by key") {
  auto result = parse(R"({"b":1,"a":[true,null,"x"]})");
  REQUIRE(result.ok);
  const Value& object = result.value;
  REQUIRE(object.is_object());
  CHECK(object.members()[0].first == "b");
  CHECK(object.find("a")->items().size() == 3);
  CHECK(object.find("missing") == nullptr);
  CHECK(dump(object) == R"({"b":1,"a":[true,null,"x"]})");
}

TEST_CASE("json: dump reads back equal") {
  for (const char* text :
       {R"({"a":[1,2.5,-3,1e-7,"\u0001\n\"",{"b":null,"c":false}],"d":123456789012})", "[]", "{}",
        R"(["\u00e4\ud83d\ude00"])", "0.1", "15.2", "1e21"}) {
    CAPTURE(text);
    auto first = parse(text);
    REQUIRE(first.ok);
    auto second = parse(dump(first.value));
    REQUIRE(second.ok);
    CHECK(first.value == second.value);
  }
}

TEST_CASE("json: equality ignores key order and treats 14 and 14.0 alike") {
  CHECK(parse(R"({"a":1,"b":2})").value == parse(R"({"b":2,"a":1})").value);
  CHECK(parse("14").value == parse("14.0").value);
  CHECK_FALSE(parse(R"({"a":1})").value == parse(R"({"a":1,"b":2})").value);
  CHECK_FALSE(parse("[1,2]").value == parse("[2,1]").value);
}
