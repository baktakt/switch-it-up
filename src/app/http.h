// One HTTPS GET into memory. Built on libcurl when the build has it
// (SIU_HAVE_CURL), otherwise every request fails with "no network".
//
// On the Switch, curl uses the console's own TLS service and certificate
// store, so the server's certificate is checked the same way the system
// checks it. Call only from a worker thread: a request can take seconds.
#pragma once

#include <atomic>
#include <cstddef>
#include <string>

namespace siu {

bool httpAvailable();

// Returns false with a short reason in `error` on any failure, including a
// status other than 200 and a body larger than `maxBytes`. Setting `cancel`
// aborts a running request.
bool httpGet(const std::string& url, size_t maxBytes, std::string& body, std::string& error,
             const std::atomic<bool>& cancel);

// Call once before the first request and once after the last, on the same thread.
void httpGlobalInit();
void httpGlobalCleanup();

}  // namespace siu
