#pragma once
// OnGUI (GUI-5, Docs/features/on-gui.md): immediate controls for debugging, drawn over the game. A script's OnGUI
// records its GUI.* calls and hands them over once per object and frame (op "gui.submit"); the engine lays them out,
// takes the pointer, keys and gamepad, and draws them. What the player did comes back with the next submit, so a
// click reaches the script one frame later.
//
// The list is a JSON array, one array per call: [kind, id, text, value, a, b, items, rect].
//   "win" (value = debug, a/b = start position, rect = [0,0,width,height])  "h" "v" "scroll" (a = height)  "end"
//   "label" "button" "repeat" "slider" (a = min, b = max) "toggle" "field" "area" (a = lines) "toolbar"
//   "grid" (a = columns) "progress" "image" (text = asset, a/b = size) "space" (a = pixels)
#include "RHI/RHI.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

struct yyjson_val;

namespace bdg {
class Batch2D;
class Font;

class OnGui {
public:
  static OnGui& Instance();

  struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool Has(const glm::vec2& p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
  };
  struct Input {
    glm::vec2 mouse{-1, -1}; // same units as the screen rectangle
    bool down = false;
    float wheel = 0;
    std::string text;
    int backspaces = 0;
    bool enter = false;
    int navX = 0, navY = 0;
    bool activate = false, padToggle = false; // pad: A presses, Back moves the focus into the windows and out again
  };
  struct Capture { bool pointer = false, keyboard = false, pad = false; };

  bool debugEnabled = true; // off in a Shipping build: "debug" windows are left out

  void Reset();
  void BeginFrame(); // the scripts are about to run OnGUI: last frame's lists go
  // One object's list. Returns {"debug":bool,"r":{id:value}} with what happened to those ids since they were last sent.
  std::string Submit(const std::string& owner, yyjson_val* commands);
  // The same answer for every id of the owner with news, asked before its OnGUI runs: a click is seen a frame later.
  std::string Take(const std::string& owner);
  void Update(const Input& in, const Rect& screen); // layout, then input
  void Draw(Batch2D& batch, Font* font, RHI* rhi, const std::string& assetRoot);
  bool Empty() const { return lists_.empty(); }
  // What the game must not see: a press that began on a window, typing into a field, the pad while it is in the windows.
  Capture Guard(const glm::vec2& mouse, bool down);

  // For tests: where the control (or window) with this id was last laid out, in screen units.
  bool Find(const std::string& owner, const std::string& id, Rect& out) const;
  size_t Controls() const { return items_.size(); }
  float UpdateMs() const { return updateMs_; }
  float DrawMs() const { return drawMs_; }

private:
  struct Node {
    std::string kind, id, text, str; // str: the value of fields
    double value = 0, a = 0, b = 0;
    std::vector<std::string> items;
    bool hasRect = false;
    Rect rect;
    std::vector<int> children; // indices into the owner's nodes
  };
  struct List {
    std::vector<Node> nodes;
    std::vector<int> roots;
  };
  struct Item { // a laid out control, in virtual units
    Node* node = nullptr;
    const std::string* owner = nullptr;
    std::string id; // owner + '\n' + id
    Rect rect, clip;
    int window = 0; // drawing order group
    int part = -1;  // toolbar / grid cell
  };
  struct WindowState {
    glm::vec2 pos{0};
    bool placed = false, collapsed = false;
    uint64_t z = 0;
  };
  struct Result { int type = 0; double number = 0; std::string text; }; // 1 true, 2 bool, 3 number, 4 text

  std::map<std::string, List> lists_; // by owner: the same order every frame
  std::vector<Item> items_;
  std::map<std::string, WindowState> windows_;
  std::map<std::string, float> scroll_, contentHeight_;
  std::map<std::string, Result> results_;
  std::map<std::string, TextureHandle> textures_; // by asset path; kept for the run
  std::string active_, focus_, typing_, hot_;
  Rect screen_;
  float scale_ = 1;
  bool wasDown_ = false, padFocus_ = false, pointerCaptured_ = false, guardDown_ = false;
  glm::vec2 grab_{0}, lastMouse_{-1, -1};
  float held_ = 0, updateMs_ = 0, drawMs_ = 0;
  uint64_t z_ = 0;

  void Layout();
  float Place(List& list, const std::string& owner, int node, Rect area, const Rect& clip, int window);
  void Interact(const Input& in, const glm::vec2& mouse);
  void Press(Item& item, const glm::vec2& mouse);
  void Set(const Item& item, int type, double number, const std::string& text = {});
  bool Over(const glm::vec2& mouse) const;
};

} // namespace bdg
