#pragma once
// Semantic versions and ranges for packages (1.0 package system, Docs/features/packages.md).
//
//   Version: MAJOR.MINOR.PATCH[-prerelease][+build]   ("1.2" and "1" are read as 1.2.0 and 1.0.0)
//   Range:   "1.2.3" or "=1.2.3" exact, ">=1.0 <2.0" (spaces = and), "^1.2.0" (>=1.2.0 <2.0.0; ^0.3.1 -> <0.4.0),
//            "~1.2.0" (>=1.2.0 <1.3.0), "1.x" / "1.2.*", "*" or "" (any), "a || b" (either).
// Prereleases (1.0.0-beta) only match a range that names a prerelease of the same MAJOR.MINOR.PATCH, as npm does.
#include <optional>
#include <string>
#include <vector>

namespace bdg {

struct Semver {
  int major = 0, minor = 0, patch = 0;
  std::string pre; // "" = a release
  static std::optional<Semver> Parse(const std::string& text);
  std::string ToString() const;
  int Compare(const Semver& o) const; // <0, 0, >0 (build metadata ignored)
  bool operator<(const Semver& o) const { return Compare(o) < 0; }
  bool operator==(const Semver& o) const { return Compare(o) == 0; }
};

class SemverRange {
public:
  // false + a message for text that is not a range
  static std::optional<SemverRange> Parse(const std::string& text, std::string* error = nullptr);
  bool Satisfies(const Semver& v) const;
  const std::string& Text() const { return text_; }
  // the highest of `versions` the range takes (nullopt: none)
  std::optional<Semver> Best(const std::vector<Semver>& versions) const;

private:
  struct Cmp {
    enum Op { Eq, Lt, Le, Gt, Ge } op;
    Semver v;
  };
  std::vector<std::vector<Cmp>> any_; // || of && lists
  std::string text_;
};

} // namespace bdg
