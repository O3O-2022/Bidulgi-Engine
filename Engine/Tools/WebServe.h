#pragma once
// `bdg serve <folder> [--port N]`: a small local web server for testing a web build (bdg build --platform web).
// Listens on 127.0.0.1 only, GET only, one thread per connection; stops when `stop` becomes true (or never when null).
#include <atomic>
#include <string>

namespace bdg {

// Blocks while serving. `onReady` text (the URL) goes to `log` before the first request; returns 0 at a clean stop,
// non-zero with `error` filled when the port or the folder cannot be used.
int ServeFolder(const std::string& folder, int port, std::string& log, std::string& error, std::atomic<bool>* stop = nullptr);

// The Content-Type for a file name (".wasm" -> application/wasm, ...). Exposed for tests.
const char* MimeType(const std::string& name);

// The file a request path maps to inside `root`, or "" when it leaves the folder, is not a file, or has a bad escape.
// "/" and "/dir/" map to index.html. Exposed for tests.
std::string ResolveRequestPath(const std::string& root, const std::string& target);

} // namespace bdg
