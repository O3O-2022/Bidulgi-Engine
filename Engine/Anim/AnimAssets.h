#pragma once
// Animation documents of a project (lane C): `.animedit` (key layers + notifies over an imported clip), `.anim`
// (clips of their own, e.g. baked layers) and `.montage`, by path relative to the project's Assets folder. Read from
// the files on first use and kept in memory; every edit goes through the command bus as one "animasset" command
// (the whole new text; undo puts the old text back) and is written to the file at once, so the Animation editor,
// the editor preview and play mode all see the same document.
#include "Anim/AnimEdit.h"
#include "Anim/Montage.h"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class AnimAssets {
public:
  static AnimAssets& Instance();
  void SetRoot(const std::string& assetsRoot); // forgets documents of another root
  const std::string& Root() const { return root_; }
  uint64_t Revision() const { return revision_; } // changes on every write (runtimes reload what they cached)

  bool Read(const std::string& path, std::string& text);   // memory, else the file
  bool Write(const std::string& path, const std::string& text, std::string* error = nullptr); // memory + file
  bool Remove(const std::string& path);                     // memory + file
  bool Exists(const std::string& path);
  void Remember(const std::string& path, const std::string& text); // memory only (tests, generated content)
  void Clear();

  std::vector<std::string> List(const std::string& ext); // ".animedit" / ".anim" / ".montage", sorted
  // The .animedit of a model's clip (null: none) and where it is / would be ("Anim/<Model>_<Clip>.animedit").
  std::shared_ptr<const AnimClipEdit> Edit(const std::string& model, const std::string& clip);
  std::string EditPath(const std::string& model, const std::string& clip);
  std::shared_ptr<const MontageDef> Montage(const std::string& path); // parsed (length not set), null = unreadable
  // Clips of `.anim` files made for `model`, read against its skeleton.
  std::vector<AnimClip> ClipsFor(const std::string& model, const Skeleton& sk);

private:
  struct Doc {
    std::string text;
    bool removed = false;
    std::shared_ptr<AnimClipEdit> edit;
    std::shared_ptr<MontageDef> montage;
  };
  std::string root_;
  std::map<std::string, Doc> docs_;
  uint64_t revision_ = 1;
  uint64_t listedAt_ = 0;
  std::map<std::string, std::vector<std::string>> listed_; // by extension, at listedAt_
  Doc* Load(const std::string& path);
};

// Registers the "animasset" command: {"path":"Anim/Hero_Wave.animedit", "text":"..." | null, "label":"Add key"}.
void RegisterAnimAssetCommand();
std::string AnimAssetCommandArgs(const std::string& path, const std::string* text, const std::string& label); // text null: remove
}
