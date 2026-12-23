#pragma once
// Convenience tools: git status in the Project panel (docs/planning/convenience-features.md). Runs `git status` for the
// project's Assets folder and answers per path: modified (M), new (+), deleted (D), conflict (!). Folders show the
// strongest state of what is inside. No git, or not a repository: everything answers 0 and nothing is drawn.
#include <map>
#include <string>

namespace bdg {
class GitStatus {
public:
  // Reads the status of `assetsDir` (blocking, tens of ms). Returns true when the answers changed.
  bool Refresh(const std::string& assetsDir);
  // State of an asset path relative to the Assets folder ("Tex/a.png"), or of a folder ("Tex"): 'M', '+', 'D', '!' or 0.
  char CodeFor(const std::string& path) const;
  bool Available() const { return available_; }
  size_t Count() const { return files_.size(); }
  // `git status --porcelain=v1 -z` text -> path (relative to `prefix`, the Assets folder inside the repository, "" or "Assets/") -> state.
  static std::map<std::string, char> Parse(const std::string& porcelain, const std::string& prefix);
  static std::string Describe(char code); // "수정됨", "새 파일", "삭제됨", "충돌"

private:
  std::map<std::string, char> files_;
  bool available_ = false;
};
} // namespace bdg
