#include "doctest.h"
#include "fz/hub_address.h"

using namespace fz::hub;

TEST_CASE("hub_address: websocket_url formats host port and path") {
  CHECK(websocket_url("192.168.1.20", 8787) == "ws://192.168.1.20:8787/frame");
  CHECK(websocket_url("hub.local", 8787, "frame") == "ws://hub.local:8787/frame");
  CHECK(websocket_url("fe80::1", 8787) == "ws://[fe80::1]:8787/frame");
}

TEST_CASE("hub_address: choose prefers a manual URL") {
  CHECK(choose(std::string(" ws://192.168.178.20:8787/frame "), std::string("ws://10.0.0.5:8787/frame")) ==
        "ws://192.168.178.20:8787/frame");
  CHECK(choose(std::string("  "), std::string("ws://192.168.178.12:8787/frame")) ==
        "ws://192.168.178.12:8787/frame");
  CHECK_FALSE(choose(std::nullopt, std::nullopt).has_value());
  CHECK_FALSE(choose(std::string(""), std::string("")).has_value());
}

TEST_CASE("hub_address: is_manual_url") {
  CHECK(is_manual_url(""));
  CHECK(is_manual_url("ws://192.168.178.20:8787/frame"));
  CHECK(is_manual_url("wss://hub.example/frame"));
  CHECK_FALSE(is_manual_url("http://192.168.178.20:8787/frame"));
}

TEST_CASE("hub_address: same_service_type") {
  CHECK(same_service_type("_fernanzeiger._tcp"));
  CHECK(same_service_type("_fernanzeiger._tcp."));
  CHECK(same_service_type("_fernanzeiger._tcp.local."));
  CHECK_FALSE(same_service_type("_http._tcp"));
}

TEST_CASE("hub_address: parse_ws_url") {
  ParsedUrl out;
  REQUIRE(parse_ws_url("ws://192.168.1.20:8787/frame", &out));
  CHECK(out.host == "192.168.1.20");
  CHECK(out.port == 8787);
  CHECK(out.path == "/frame");
  CHECK_FALSE(out.tls);

  REQUIRE(parse_ws_url("wss://hub.example/frame", &out));
  CHECK(out.host == "hub.example");
  CHECK(out.port == 443);
  CHECK(out.tls);

  REQUIRE(parse_ws_url("ws://[fe80::1]:8787/frame", &out));
  CHECK(out.host == "fe80::1");
  CHECK(out.port == 8787);

  CHECK_FALSE(parse_ws_url("http://x/frame", &out));
  CHECK_FALSE(parse_ws_url("ws://", &out));
}
