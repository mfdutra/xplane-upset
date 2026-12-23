#pragma once
// Serves the control page and its JSON API. Two listeners:
//  - local: 127.0.0.1 only, always on, trusted (this is the in-sim window)
//  - LAN: off until enabled, every API call needs a session obtained with a PIN
// Handlers run on server threads. They never touch the engine; they queue
// commands and read the last published state.
#include <filesystem>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "core/config.h"

namespace upset {

enum class Action { Arm, Disarm, Trigger, Stop };
struct SetNetwork {
  bool enabled;
};
using Command = std::variant<Config, Action, SetNetwork>;

class WebServer {
 public:
  explicit WebServer(std::filesystem::path webRoot);
  ~WebServer();

  // Starts the local listener, on any free port if the preferred one is
  // taken. Returns the port, or 0 on failure.
  int startLocal(int preferredPort);

  // Every start makes a new PIN and invalidates earlier sessions.
  bool startLan(int port);
  void stopLan();
  bool lanEnabled() const;
  std::string pin() const;

  // Call from the main thread.
  void publish(nlohmann::json state);
  std::vector<Command> takeCommands();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// This computer's address on the local network, or empty.
std::string lanAddress();

}  // namespace upset
