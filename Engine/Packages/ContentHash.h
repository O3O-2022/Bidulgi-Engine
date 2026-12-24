#pragma once
// SHA-256 (FIPS 180-4) and the content hash of a package folder: "sha256-<hex>" over every file's relative path and
// bytes in path order (hidden names such as .git left out, as the asset database skips them; CRLF in text files read as LF), so the same content gives the same hash on any
// machine and any copy. Packages/lock.json keeps it; installing checks it.
#include <cstdint>
#include <string>
#include <vector>

namespace bdg {

class Sha256 {
public:
  Sha256();
  void Update(const void* data, size_t size);
  void Update(const std::string& s) { Update(s.data(), s.size()); }
  std::string HexDigest(); // finishes: 64 lowercase hex digits

private:
  void Block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t used_ = 0;
  uint64_t bits_ = 0;
};

std::string Sha256Hex(const std::string& data);
// "sha256-..." of a folder's files; "" when it cannot be read. files: how many were hashed.
std::string FolderContentHash(const std::string& dir, size_t* files = nullptr);

} // namespace bdg
