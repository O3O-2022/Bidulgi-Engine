// Counts the program's C++ allocations (operator new) for the Profiler tab's "allocations per frame" (queue 7-3b).
// Compiled into the editor and the player only; not under AddressSanitizer (which has its own allocator hooks).
#ifndef BDG_ASAN
#include <cstdlib>
#include <new>

namespace bdg { void AllocCounterAdd(size_t bytes); }

void* operator new(size_t n) {
  bdg::AllocCounterAdd(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](size_t n) {
  bdg::AllocCounterAdd(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new(size_t n, const std::nothrow_t&) noexcept {
  bdg::AllocCounterAdd(n);
  return std::malloc(n ? n : 1);
}
void* operator new[](size_t n, const std::nothrow_t&) noexcept {
  bdg::AllocCounterAdd(n);
  return std::malloc(n ? n : 1);
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
#endif
