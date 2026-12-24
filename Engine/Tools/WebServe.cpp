#include "Tools/WebServe.h"
#include "Core/Utf8Path.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

#include <winsock2.h>
#include <ws2tcpip.h>

namespace bdg {
namespace fs = std::filesystem;

const char* MimeType(const std::string& name) {
  const size_t dot = name.rfind('.');
  std::string e = dot == std::string::npos ? std::string() : name.substr(dot);
  for (char& ch : e) ch = (char)std::tolower((unsigned char)ch);
  if (e == ".html" || e == ".htm") return "text/html; charset=utf-8";
  if (e == ".js" || e == ".mjs") return "text/javascript; charset=utf-8";
  if (e == ".wasm") return "application/wasm";
  if (e == ".json") return "application/json";
  if (e == ".css") return "text/css; charset=utf-8";
  if (e == ".txt") return "text/plain; charset=utf-8";
  if (e == ".png") return "image/png";
  if (e == ".jpg" || e == ".jpeg") return "image/jpeg";
  if (e == ".svg") return "image/svg+xml";
  if (e == ".ico") return "image/x-icon";
  return "application/octet-stream"; // .data, .bpak, ...
}

std::string ResolveRequestPath(const std::string& root, const std::string& target) {
  std::string path = target.substr(0, target.find_first_of("?#"));
  std::string decoded;
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i] == '%') {
      if (i + 2 >= path.size()) return {};
      auto hex = [](char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; };
      const int a = hex(path[i + 1]), b = hex(path[i + 2]);
      if (a < 0 || b < 0) return {};
      decoded += (char)(a * 16 + b);
      i += 2;
    } else decoded += path[i];
  }
  if (decoded.empty() || decoded[0] != '/' || decoded.find('\0') != std::string::npos || decoded.find('\\') != std::string::npos) return {};
  if (decoded.back() == '/') decoded += "index.html";
  fs::path rel;
  for (size_t at = 1; at <= decoded.size();) { // every segment: no "..", no drive letters, no empty
    size_t end = decoded.find('/', at);
    if (end == std::string::npos) end = decoded.size();
    const std::string seg = decoded.substr(at, end - at);
    if (seg == "..") return {};
    if (!seg.empty() && seg != ".") {
      if (seg.find(':') != std::string::npos) return {};
      rel /= PathU8(seg);
    }
    at = end + 1;
  }
  std::error_code ec;
  const fs::path file = PathU8(root) / rel;
  if (!fs::is_regular_file(file, ec)) return {};
  return PathToU8(file);
}

namespace {
void SendAll(SOCKET s, const char* data, size_t n) {
  while (n > 0) {
    const int sent = send(s, data, (int)std::min<size_t>(n, 1 << 20), 0);
    if (sent <= 0) return;
    data += sent;
    n -= (size_t)sent;
  }
}

void Reply(SOCKET s, int code, const char* what, const char* type, const std::string& body, bool head) {
  const std::string h = std::format("HTTP/1.1 {} {}\r\nContent-Type: {}\r\nContent-Length: {}\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n", code, what, type, body.size());
  SendAll(s, h.data(), h.size());
  if (!head) SendAll(s, body.data(), body.size());
}

void Handle(SOCKET s, std::string root) {
  std::string req;
  char buf[4096];
  while (req.find("\r\n\r\n") == std::string::npos && req.size() < 16384) {
    const int n = recv(s, buf, sizeof buf, 0);
    if (n <= 0) break;
    req.append(buf, (size_t)n);
  }
  const size_t sp1 = req.find(' '), sp2 = sp1 == std::string::npos ? sp1 : req.find(' ', sp1 + 1);
  if (sp2 == std::string::npos) { closesocket(s); return; }
  const std::string method = req.substr(0, sp1), target = req.substr(sp1 + 1, sp2 - sp1 - 1);
  if (method != "GET" && method != "HEAD") Reply(s, 405, "Method Not Allowed", "text/plain", "GET only", false);
  else {
    const std::string file = ResolveRequestPath(root, target);
    if (file.empty()) Reply(s, 404, "Not Found", "text/plain", "not found", method == "HEAD");
    else {
      std::ifstream in(PathU8(file), std::ios::binary);
      const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      Reply(s, 200, "OK", MimeType(file), body, method == "HEAD");
    }
  }
  shutdown(s, SD_SEND);
  closesocket(s);
}
} // namespace

int ServeFolder(const std::string& folder, int port, std::string& log, std::string& error, std::atomic<bool>* stop) {
  std::error_code ec;
  if (!fs::is_directory(PathU8(folder), ec)) { error = "폴더가 없음: " + folder; return 1; }
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { error = "네트워크를 시작할 수 없음 (WSAStartup)"; return 1; }
  SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == INVALID_SOCKET) { error = "소켓을 만들 수 없음"; WSACleanup(); return 1; }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons((u_short)port);
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  if (bind(listener, (sockaddr*)&addr, sizeof addr) != 0 || listen(listener, 16) != 0) {
    error = std::format("포트 {}를 쓸 수 없음 (이미 쓰는 프로그램이 있을 수 있음) → --port로 다른 번호를 주세요", port);
    closesocket(listener);
    WSACleanup();
    return 1;
  }
  log = std::format("http://localhost:{}/  ({} 폴더, Ctrl+C로 끝)", port, folder);
  std::fputs((log + "\n").c_str(), stdout);
  std::fflush(stdout);
  while (!stop || !stop->load()) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(listener, &set);
    timeval tv{0, 200000};
    if (select(0, &set, nullptr, nullptr, &tv) <= 0) continue;
    SOCKET c = accept(listener, nullptr, nullptr);
    if (c == INVALID_SOCKET) continue;
    std::thread(Handle, c, folder).detach();
  }
  closesocket(listener);
  WSACleanup();
  return 0;
}

} // namespace bdg
