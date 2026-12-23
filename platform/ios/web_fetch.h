// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rb::platform::ios {

struct WebReply {
  int status = 0;  ///< 0 when nothing came back; `error` says why
  std::string content_type, error;
  std::vector<std::uint8_t> body;
};

// Fetches for the few game servers the app may talk to; every other address stays offline. Returns false,
// without calling `done`, for an address that is not one of them. `done` runs later on a background thread.
bool FetchGameServer(const std::string& url, const std::vector<std::uint8_t>& post,
                     std::function<void(WebReply)> done);

}  // namespace rb::platform::ios
