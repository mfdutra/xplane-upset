#include "core/web_server.h"

#include <httplib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace upset {
namespace {

using nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr int kMaxPinFailures = 5;
constexpr auto kPinLockout = std::chrono::seconds(60);
constexpr const char* kCookie = "upset_session";

std::string randomDigits(int n) {
  std::random_device rd;
  std::uniform_int_distribution<int> digit(0, 9);
  std::string s(n, '0');
  std::generate(s.begin(), s.end(), [&] { return static_cast<char>('0' + digit(rd)); });
  return s;
}

void reply(httplib::Response& res, int status, const json& body) {
  res.status = status;
  res.set_content(body.dump(), "application/json");
}
void fail(httplib::Response& res, int status, const std::string& error) {
  reply(res, status, {{"error", error}});
}

// Stops other web sites, open in a browser on this computer or the network,
// from driving this API: a rebound DNS name fails the Host check, and
// cross-site requests fail the Origin check.
bool isSameSite(const httplib::Request& req) {
  static const std::regex allowedHost(R"((localhost|\d{1,3}(\.\d{1,3}){3})(:\d+)?)");
  const std::string host = req.get_header_value("Host");
  return std::regex_match(host, allowedHost) &&
         (!req.has_header("Origin") || req.get_header_value("Origin") == "http://" + host);
}

std::string sessionOf(const httplib::Request& req) {
  static const std::regex pattern(std::string("(?:^|;\\s*)") + kCookie + "=(\\d+)");
  const std::string cookies = req.get_header_value("Cookie");
  std::smatch m;
  return std::regex_search(cookies, m, pattern) ? m[1].str() : "";
}

}  // namespace

struct WebServer::Impl {
  struct Listener {
    httplib::Server server;
    std::thread thread;
  };

  std::filesystem::path webRoot;
  std::unique_ptr<Listener> local, lan;
  std::vector<std::unique_ptr<Listener>> retired;  // stopped, joined at the end
  std::atomic<bool> lanOn{false};

  mutable std::mutex mutex;  // guards everything below
  json state = json::object();
  std::vector<Command> commands;
  std::string pin;
  std::set<std::string> sessions;
  int pinFailures = 0;
  Clock::time_point lockedUntil{};

  void enqueue(Command c) {
    const std::lock_guard lock(mutex);
    commands.push_back(std::move(c));
  }

  bool authorized(const httplib::Request& req, bool isLan) const {
    if (!isLan) return true;
    const std::lock_guard lock(mutex);
    return lanOn && sessions.contains(sessionOf(req));
  }

  void login(const httplib::Request& req, httplib::Response& res) {
    const std::string attempt = json::parse(req.body).at("pin").get<std::string>();
    const std::lock_guard lock(mutex);
    if (Clock::now() < lockedUntil) return fail(res, 429, "Too many attempts. Wait a minute.");
    if (!lanOn || attempt != pin) {
      if (++pinFailures >= kMaxPinFailures) {
        pinFailures = 0;
        lockedUntil = Clock::now() + kPinLockout;
      }
      return fail(res, 401, "Wrong PIN");
    }
    pinFailures = 0;
    const std::string session = randomDigits(32);
    sessions.insert(session);
    res.set_header("Set-Cookie",
                   std::string(kCookie) + "=" + session + "; Path=/; HttpOnly; SameSite=Strict");
    reply(res, 200, {{"ok", true}});
  }

  void addRoutes(httplib::Server& s, bool isLan) {
    // One request per connection: polling clients would otherwise occupy the
    // worker threads between requests.
    s.set_keep_alive_max_count(1);
    s.set_read_timeout(3);
    s.set_write_timeout(3);
    s.set_payload_max_length(64 * 1024);
    s.new_task_queue = [] { return new httplib::ThreadPool(4); };
    // The default lets two programs share a port on some systems.
    s.set_socket_options([](socket_t sock) {
      const int on = 1;
#ifdef _WIN32
      setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on),
                 sizeof on);
#else
      setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
    });
    s.set_default_headers({{"Cache-Control", "no-store"},
                           {"X-Content-Type-Options", "nosniff"},
                           {"X-Frame-Options", "DENY"}});

    s.set_pre_routing_handler([](const httplib::Request& req, httplib::Response& res) {
      if (isSameSite(req)) return httplib::Server::HandlerResponse::Unhandled;
      fail(res, 403, "Forbidden");
      return httplib::Server::HandlerResponse::Handled;
    });
    s.set_exception_handler(
        [](const httplib::Request&, httplib::Response& res, std::exception_ptr e) {
          try {
            std::rethrow_exception(e);
          } catch (const json::exception&) {
            fail(res, 400, "Invalid request");
          } catch (...) {
            fail(res, 500, "Internal error");
          }
        });

    s.Get("/", [this](const httplib::Request&, httplib::Response& res) {
      std::ifstream in(webRoot / "index.html", std::ios::binary);
      if (!in) return fail(res, 500, "The plugin's web/index.html is missing");
      std::ostringstream page;
      page << in.rdbuf();
      res.set_content(page.str(), "text/html; charset=utf-8");
    });

    const auto guarded = [this, isLan](auto handler) {
      return [this, isLan, handler](const httplib::Request& req, httplib::Response& res) {
        if (!authorized(req, isLan)) return fail(res, 401, "PIN required");
        handler(req, res);
      };
    };

    s.Get("/api/state", guarded([this, isLan](const httplib::Request&, httplib::Response& res) {
      const std::lock_guard lock(mutex);
      json out = state;
      out["local"] = !isLan;
      if (isLan) out.erase("network");  // the PIN is only for the local window
      reply(res, 200, out);
    }));
    s.Post("/api/config", guarded([this](const httplib::Request& req, httplib::Response& res) {
      const Config c = sanitized(json::parse(req.body).get<Config>());
      enqueue(c);
      reply(res, 200, c);
    }));
    s.Post("/api/action", guarded([this](const httplib::Request& req, httplib::Response& res) {
      static const std::map<std::string, Action> actions{{"arm", Action::Arm},
                                                         {"disarm", Action::Disarm},
                                                         {"trigger", Action::Trigger},
                                                         {"stop", Action::Stop}};
      const auto it = actions.find(json::parse(req.body).at("action").get<std::string>());
      if (it == actions.end()) return fail(res, 400, "Unknown action");
      enqueue(it->second);
      reply(res, 200, {{"ok", true}});
    }));

    if (isLan) {
      s.Post("/api/login",
             [this](const httplib::Request& req, httplib::Response& res) { login(req, res); });
    } else {
      s.Post("/api/network", [this](const httplib::Request& req, httplib::Response& res) {
        enqueue(SetNetwork{json::parse(req.body).at("enabled").get<bool>()});
        reply(res, 200, {{"ok", true}});
      });
    }
  }

  static void run(Listener& l) {
    l.thread = std::thread([&server = l.server] { server.listen_after_bind(); });
    l.server.wait_until_ready();
  }
  static void join(Listener& l) {
    if (l.thread.joinable()) l.thread.join();
  }
};

WebServer::WebServer(std::filesystem::path webRoot) : impl_(std::make_unique<Impl>()) {
  impl_->webRoot = std::move(webRoot);
}

WebServer::~WebServer() {
  stopLan();
  if (impl_->local) {
    impl_->local->server.stop();
    Impl::join(*impl_->local);
  }
  std::for_each(impl_->retired.begin(), impl_->retired.end(), [](auto& l) { Impl::join(*l); });
}

int WebServer::startLocal(int preferredPort) {
  auto l = std::make_unique<Impl::Listener>();
  impl_->addRoutes(l->server, false);
  int port = preferredPort;
  if (!l->server.bind_to_port("127.0.0.1", port)) {
    // A server object cannot be reused after a failed bind.
    l = std::make_unique<Impl::Listener>();
    impl_->addRoutes(l->server, false);
    port = l->server.bind_to_any_port("127.0.0.1");
    if (port <= 0) return 0;
  }
  Impl::run(*l);
  impl_->local = std::move(l);
  return port;
}

bool WebServer::startLan(int port) {
  stopLan();
  auto l = std::make_unique<Impl::Listener>();
  impl_->addRoutes(l->server, true);
  if (!l->server.bind_to_port("0.0.0.0", port)) return false;
  {
    const std::lock_guard lock(impl_->mutex);
    impl_->pin = randomDigits(6);
    impl_->sessions.clear();
    impl_->pinFailures = 0;
    impl_->lockedUntil = {};
  }
  impl_->lanOn = true;
  Impl::run(*l);
  impl_->lan = std::move(l);
  return true;
}

void WebServer::stopLan() {
  impl_->lanOn = false;
  if (!impl_->lan) return;
  impl_->lan->server.stop();
  // Joining could wait for a slow client, which would freeze the simulator.
  impl_->retired.push_back(std::move(impl_->lan));
}

bool WebServer::lanEnabled() const { return impl_->lanOn; }

std::string WebServer::pin() const {
  const std::lock_guard lock(impl_->mutex);
  return impl_->pin;
}

void WebServer::publish(json state) {
  const std::lock_guard lock(impl_->mutex);
  impl_->state = std::move(state);
}

std::vector<Command> WebServer::takeCommands() {
  const std::lock_guard lock(impl_->mutex);
  return std::exchange(impl_->commands, {});
}

std::string lanAddress() {
  // Connecting a UDP socket sends nothing; it only makes the system choose the
  // interface it would use. 192.0.2.1 is reserved for documentation.
  const socket_t sock = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (sock == INVALID_SOCKET) return "";
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(9);
  inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
  sockaddr_in self{};
  socklen_t len = sizeof self;
  char text[INET_ADDRSTRLEN] = "";
  if (::connect(sock, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0 &&
      ::getsockname(sock, reinterpret_cast<sockaddr*>(&self), &len) == 0)
    inet_ntop(AF_INET, &self.sin_addr, text, sizeof text);
#ifdef _WIN32
  closesocket(sock);
#else
  ::close(sock);
#endif
  return text;
}

}  // namespace upset
