#include "core/web_server.h"

#include <httplib.h>

#include <catch2/catch_test_macros.hpp>

using namespace upset;
using nlohmann::json;

namespace {
constexpr int kLan = 18687;
constexpr const char* kJson = "application/json";
json parse(const httplib::Result& r) { return json::parse(r->body); }
}  // namespace

TEST_CASE("local listener serves the page and queues commands") {
  WebServer server(WEB_ROOT);
  const int port = server.startLocal(18686);
  REQUIRE(port > 0);
  server.publish({{"armed", false}, {"network", {{"pin", "123456"}}}});
  httplib::Client c("127.0.0.1", port);

  CHECK(c.Get("/")->body.find("<!DOCTYPE html>") != std::string::npos);
  CHECK(parse(c.Get("/api/state"))["network"]["pin"] == "123456");
  CHECK(c.Post("/api/action", R"({"action":"arm"})", kJson)->status == 200);
  CHECK(c.Post("/api/config", R"({"method":"jump","pitchMaxDeg":999})", kJson)->status == 200);
  CHECK(c.Post("/api/network", R"({"enabled":true})", kJson)->status == 200);
  const auto commands = server.takeCommands();
  REQUIRE(commands.size() == 3);
  CHECK(std::get<Action>(commands[0]) == Action::Arm);
  CHECK(std::get<Config>(commands[1]).method == Method::Jump);
  CHECK(std::get<Config>(commands[1]).pitchMaxDeg == 60);
  CHECK(std::get<SetNetwork>(commands[2]).enabled);

  SECTION("bad input is rejected") {
    CHECK(c.Post("/api/action", "nonsense", kJson)->status == 400);
    CHECK(c.Post("/api/action", R"({"action":"explode"})", kJson)->status == 400);
    CHECK(c.Post("/api/config", R"({"pitchMaxDeg":"high"})", kJson)->status == 400);
    CHECK(server.takeCommands().empty());
  }
  SECTION("other web sites are rejected") {
    const httplib::Headers origin{{"Origin", "http://evil.example"}};
    CHECK(c.Post("/api/action", origin, R"({"action":"trigger"})", kJson)->status == 403);
    const httplib::Headers host{{"Host", "evil.example"}};
    CHECK(c.Get("/api/state", host)->status == 403);
    CHECK(server.takeCommands().empty());
  }
  SECTION("a second server falls back to another port") {
    WebServer other(WEB_ROOT);
    const int second = other.startLocal(port);
    CHECK(second > 0);
    CHECK(second != port);
  }
}

TEST_CASE("LAN listener needs the PIN") {
  WebServer server(WEB_ROOT);
  REQUIRE(server.startLan(kLan));
  server.publish({{"armed", false}, {"network", {{"pin", server.pin()}}}});
  httplib::Client c("127.0.0.1", kLan);
  const auto login = [&](const std::string& pin) {
    return c.Post("/api/login", json{{"pin", pin}}.dump(), kJson);
  };

  CHECK(c.Get("/api/state")->status == 401);
  CHECK(c.Post("/api/action", R"({"action":"trigger"})", kJson)->status == 401);
  CHECK(server.takeCommands().empty());
  CHECK(login("wrong")->status == 401);

  const auto ok = login(server.pin());
  REQUIRE(ok->status == 200);
  const std::string cookie = ok->get_header_value("Set-Cookie");
  const httplib::Headers session{{"Cookie", cookie.substr(0, cookie.find(';'))}};
  const auto state = c.Get("/api/state", session);
  CHECK(state->status == 200);
  CHECK_FALSE(parse(state).contains("network"));
  CHECK(c.Post("/api/network", session, R"({"enabled":true})", kJson)->status == 404);

  SECTION("guessing is locked out") {
    for (int i = 0; i < 5; ++i) login("wrong");
    CHECK(login(server.pin())->status == 429);
  }
  SECTION("restarting invalidates old sessions") {
    server.stopLan();
    CHECK_FALSE(c.Get("/api/state", session));
    REQUIRE(server.startLan(kLan));
    CHECK(c.Get("/api/state", session)->status == 401);
  }
}
