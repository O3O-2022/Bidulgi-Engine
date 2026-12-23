#include "Runtime/GitStatus.h"
#include <algorithm>
#include <filesystem>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace bdg {
namespace {
// Runs `git -C dir args` and returns its output ("" + false when git is missing or fails).
bool RunGit(const std::string& dir, const std::wstring& args, std::string& out) {
#ifdef _WIN32
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = wr;
  si.hStdError = wr;
  PROCESS_INFORMATION pi{};
  std::wstring wdir((size_t)std::max(0, MultiByteToWideChar(CP_UTF8, 0, dir.data(), (int)dir.size(), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, dir.data(), (int)dir.size(), wdir.data(), (int)wdir.size());
  std::wstring cmd = L"git -C \"" + wdir + L"\" " + args;
  const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(wr);
  if (!ok) { CloseHandle(rd); return false; }
  char buf[8192];
  DWORD got = 0;
  while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) out.append(buf, got);
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, 10000);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return code == 0;
#else
  (void)dir; (void)args; (void)out;
  return false;
#endif
}
int Rank(char c) { return c == '!' ? 4 : c == 'D' ? 3 : c == 'M' ? 2 : c == '+' ? 1 : 0; }
} // namespace

std::map<std::string, char> GitStatus::Parse(const std::string& porcelain, const std::string& prefix) {
  std::map<std::string, char> out;
  size_t i = 0;
  while (i + 3 <= porcelain.size()) {
    const size_t end = porcelain.find('\0', i);
    if (end == std::string::npos) break;
    const char x = porcelain[i], y = porcelain[i + 1];
    std::string path = porcelain.substr(i + 3, end - i - 3);
    i = end + 1;
    if (x == 'R' || x == 'C') { // a rename lists the old path next: skip it
      const size_t e2 = porcelain.find('\0', i);
      i = e2 == std::string::npos ? porcelain.size() : e2 + 1;
    }
    char code = 'M';
    if (x == 'U' || y == 'U' || (x == 'A' && y == 'A') || (x == 'D' && y == 'D')) code = '!';
    else if (x == '?' || x == 'A') code = '+';
    else if (x == 'D' || y == 'D') code = 'D';
    if (!prefix.empty()) {
      if (path.rfind(prefix, 0) != 0) continue; // outside Assets
      path = path.substr(prefix.size());
    }
    if (!path.empty() && path.back() == '/') path.pop_back(); // an untracked folder
    out[path] = code;
  }
  return out;
}

bool GitStatus::Refresh(const std::string& assetsDir) {
  std::string top, status;
  std::map<std::string, char> now;
  bool ok = RunGit(assetsDir, L"rev-parse --show-prefix", top);
  if (ok) {
    while (!top.empty() && (top.back() == '\n' || top.back() == '\r')) top.pop_back();
    ok = RunGit(assetsDir, L"status --porcelain=v1 -z --untracked-files=all -- .", status);
    if (ok) now = Parse(status, top);
  }
  const bool changed = ok != available_ || now != files_;
  available_ = ok;
  files_ = std::move(now);
  return changed;
}

char GitStatus::CodeFor(const std::string& path) const {
  if (files_.empty() || path.empty()) return 0;
  if (auto it = files_.find(path); it != files_.end()) return it->second;
  char best = 0; // a folder: the strongest state inside
  const std::string dir = path + "/";
  for (auto it = files_.lower_bound(dir); it != files_.end() && it->first.rfind(dir, 0) == 0; ++it)
    if (Rank(it->second) > Rank(best)) best = it->second;
  return best;
}

std::string GitStatus::Describe(char code) {
  switch (code) {
    case 'M': return "수정됨";
    case '+': return "새 파일";
    case 'D': return "삭제됨";
    case '!': return "충돌";
    default: return "";
  }
}
} // namespace bdg
