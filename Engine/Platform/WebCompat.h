#pragma once
// Force-included (-include) into every engine source of the web build: the few Windows CRT names the portable parts of the engine use,
// given their POSIX meaning. Not for desktop builds.
#ifdef __EMSCRIPTEN__
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <unistd.h>
inline std::FILE* _wfopen(const char* path, const wchar_t* mode) { // fs::path::c_str() is char* here; the mode literal is wide in the Windows code
  char m[8] = {};
  for (int i = 0; i < 7 && mode[i]; ++i) m[i] = (char)mode[i];
  return std::fopen(path, m);
}
inline int _fseeki64(std::FILE* f, long long off, int origin) { return fseeko(f, (off_t)off, origin); }
inline long long _ftelli64(std::FILE* f) { return (long long)ftello(f); }
inline int localtime_s(std::tm* out, const std::time_t* t) { return localtime_r(t, out) ? 0 : 1; }
inline int GetCurrentProcessId() { return (int)getpid(); }
#define sscanf_s sscanf
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#endif
