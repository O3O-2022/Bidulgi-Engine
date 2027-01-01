#pragma once
#include "UI/UI.h"
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bdg {
// ---- Docking: split tree of tabbed panels (queue 1-1) ----------------------------------------
// A node is either a split (row = a left / b right, column = a top / b bottom, ratio = a's share) or a
// leaf (tab group: panel ids + selected tab). Panel contents are the Dock widget's children; a child's id
// is the panel id. Only the selected tab of each leaf is laid out, the rest are hidden.
struct DockRect {
  float x = 0, y = 0, w = 0, h = 0;
  bool Contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

struct DockNode {
  bool split = false, alive = true;
  Axis axis = Axis::Row;
  float ratio = 0.5f;
  int a = -1, b = -1, parent = -1;
  std::vector<std::string> tabs;
  int sel = 0;
  DockRect rect; // computed by layout
};

enum class DockZone { None = -1, Center, Left, Right, Top, Bottom };

struct DockState {
  std::vector<DockNode> nodes;
  int root = -1;
  std::unordered_set<int> iconLeaves;                  // leaves whose tabs have room for their icons (last layout)
  std::unordered_map<std::string, std::string> titles; // panel id -> tab label
  std::unordered_map<std::string, std::string> notes;  // panel id -> a short state shown at the right of its tab bar ("Playing")
  // Panels opened only from a menu (Package Manager): Load keeps them when the saved layout has them, but never adds
  // them to a layout saved without them (other known panels missing from a saved layout are added to its first leaf).
  std::unordered_set<std::string> menuOnly;
  std::string spill; // a panel asked for but not in this layout joins the tabs beside this one ("" = it stays out)
  std::unordered_map<std::string, DockRect> tabRects;  // computed each layout (only the tabs that fit)
  std::function<void(const std::string& panel)> onHelp; // the "?" at the right end of a wide tab bar (convenience tools): opens the panel's page
  DockRect HelpRect(int leaf) const;                     // where that "?" is (w = 0: this leaf shows none)
  std::unordered_map<int, DockRect> overflowRects;     // leaf -> its "»" button when some tabs do not fit (computed each layout)
  std::unordered_map<std::string, DockRect> bodyRects; // visible content area of each shown panel
  std::string layoutPath;                              // changes are saved here ("" = not saved)
  // Narrowest a panel may get (UI units, by panel id; others kMinPane). Side-by-side panes keep these while the
  // dock is wide enough (the saved ratio is kept for when it is again); MinWidth(root) = what the whole needs.
  std::unordered_map<std::string, float> minWidth;
  float MinWidth(int node) const;

  // Interaction state (mouse coordinates in UI units).
  int dragSplit = -1, hoverSplit = -1;
  std::string pressTab;
  float pressX = 0, pressY = 0, mouseX = 0, mouseY = 0;
  bool tabDragging = false;
  int dropLeaf = -1;
  DockZone dropZone = DockZone::None;

  static constexpr float kGap = 1.f, kGrab = 4.f, kMinPane = 80.f;

  int AddLeaf(std::vector<std::string> tabs, int sel = 0);
  int AddSplit(Axis axis, float ratio, int a, int b);
  int FindLeaf(const std::string& panel) const;
  // The asset drawer (Ctrl+Space, UX-3): the bottom row that holds `panel` folds down to its tab bar and comes back to the
  // ratio it had; when it is open but another tab is in front, the first press brings the panel forward. Returns true when open.
  bool ToggleDrawer(const std::string& panel, float tabBarPx);
  bool DrawerFolded() const { return drawerRatio > 0.f; }
  float drawerRatio = 0.f; // the split ratio to restore while folded
  bool SelectPanel(const std::string& panel);           // shows the panel's tab in its leaf
  void MovePanel(const std::string& panel, int targetLeaf, DockZone zone);
  DockRect ZoneRect(int leaf, DockZone zone) const;     // drop preview area
  std::string Describe() const;                          // compact text form for logs and tests
  bool Save(const std::string& path) const;              // JSONL, one node per line, root first
  bool Load(const std::string& path);                    // false (state unchanged) if missing or invalid

private:
  void Replace(int oldNode, int newNode);                // puts newNode where oldNode hangs in the tree
  std::string DescribeNode(int n) const;
};

std::unique_ptr<Widget> MakeDock(std::string id, std::shared_ptr<DockState> state);
}
