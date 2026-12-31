#pragma once
// Editor data side: the open scene, the command bus, the selection, and the Hierarchy / Inspector panels
// built from them by reflection. Panels never write the scene directly: a committed field becomes a "set"
// command; Ctrl+Z / Ctrl+Y undo and redo through the bus. (Temporary home until the editor module exists.)
#include "UI/Shortcuts.h"
#include "Assets/AssetRefs.h"
#include "Assets/AssetImport.h"
#include "Scene/DefaultScene.h"
#include "Core/Command.h"
#include "Runtime/GitStatus.h"
#include "Scene/Scene.h"
#include "UI/UI.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace bdg {
class AssetDatabase;
class EditorModel {
public:
  EditorModel();
  Scene scene;
  CommandBus bus{scene};

  void Attach(UIContext& ui, Widget& hierarchy, Widget& inspector, Widget* history = nullptr);
  void Select(const std::string& id);
  const std::string& Selected() const { return selected_; }          // primary (last clicked)
  const std::vector<std::string>& Selection() const { return selection_; }
  std::function<void()> beforeSave, afterSave; // 7-2: the Sequencer puts its preview back around a save
  void ClearSelection() { selected_.clear(); selection_.clear(); pendingSelect_.clear(); } // nothing selected (lane C: Animation workspace)
  void SetSelection(std::vector<std::string> ids);                   // last one becomes primary
  // Component values (queue 2-4b): copy / paste between objects, presets as <presetDir>/<Type>.preset
  bool CopyComponent(const std::string& type);
  bool SavePreset(const std::string& type);
  bool LoadPreset(const std::string& type, std::string& valueJson) const;
  std::string PresetPath(const std::string& type) const;
  std::string presetDir;                                             // set by the engine (project Presets folder)
  static const char* const kMixed;                                   // shown when selected objects differ: "—"
  bool Duplicate();                    // selected object + components, as one undo step
  bool DeleteSelected();
  size_t fieldChanges = 0;             // fields changed this session (drained from Registry each frame)
  bool playing = false;                // play mode (queue 3-6, Runtime/PlayMode): the scene is the play world
  void ValuesChanged() { needRefresh_ = true; }       // the running game changed values: refresh the Inspector
  void SceneReplaced() { needRebuild_ = true; }       // the whole scene was swapped (play mode stopped)
  // Fields the user changed while playing ("id|Component.field"): marked in the Inspector (3-6b).
  void SetPlayChanged(std::set<std::string> keys) { if (keys != playChanged_) { playChanged_ = std::move(keys); needRefresh_ = true; } }
  std::string tool = "move";          // active scene tool (gizmos: 3-3)
  void Update();                       // once per frame after input: rebuild / refresh panels if needed
  bool Autosave();                     // scene + command log to .cache/autosave/ (after a guarded crash)
  // Scene file (queue 2-2). Opening is not an edit: history starts fresh. Saving writes the .scene JSONL.
  bool OpenScene(const std::string& path);
  // An asset moved (queue 2-3): string fields holding the old path are set to the new one, as one undo step.
  int RetargetAssetPath(const std::string& from, const std::string& to);
  // Project panel (queue 2-5, ProjectPanel.cpp): folder tree + list, C++ .h/.cpp pairs as one item.
  void AttachProject(Widget& panel, AssetDatabase* db);
  void RebuildProject();
  GitStatus git;                                          // convenience tools: git state of the Assets folder (Project tiles and rows)
  void RefreshGit();                                      // ask git now (also every few seconds from Update)
  void ProjectChanged() { needProject_ = true; }         // the asset database changed on disk
  bool RenameProjectItem(const std::string& newName);  // a pair renames both files
  bool OpenProjectItem();                              // default app (a pair opens both files)
  std::vector<std::string> ProjectItemFiles(const std::string& key) const;
  const std::string& ProjectSelected() const { return projectSelected_; }
  // Previews (E-1). The engine sets these: a thumbnail texture for a Project tile (invalid = draw the type icon),
  // and the drawing of the Inspector's preview of an asset.
  std::function<TextureHandle(const AssetRecord&)> thumbnailFor;
  std::function<void(Widget&, UIContext&, const std::string& path)> drawPreview;
  std::function<void()> textureImportChanged; // an image's import setting (.meta) was written in Details: sprites read their images again
  std::function<void()> materialFileChanged; // a .material was written by the editor (graph or Details): the material library drops what it resolved
  std::function<void(Widget& inspector, const std::string& path)> assetInspectorExtra; // 5-2b: the material graph's selected node, added above a material's parameters
  bool projectTiles = true;                 // Project panel: tiles with thumbnails (false: list rows)
  // Asset drawer (UX-3): a kind filter (importer name, "" = all folders' everything), newest first, bigger previews
  std::string projectKind;
  bool projectRecent = false, projectBig = false;
  double gitAt_ = -1000;                    // steady-clock seconds of the last git status
  double projectRebuildMs = 0;              // how long the last Project rebuild took (a check keeps it small with 10,000 assets)
  std::string projectPrefsPath_;
  int projectListFrom_ = -1, projectListTo_ = -1, projectListCount_ = 0; // list mode: the rows built (-1: all of them)
  int projectFirstRow_ = -1;                // tile rows scrolled past (tiles are built for the visible rows only)
  void SetProjectTiles(bool on) { projectTiles = on; projectThumb = on ? (projectThumb ? projectThumb : projectThumbLast) : 0; needProject_ = true; SaveProjectPrefs(); }
  // Unity-like Project panel: favourites (starred folders, saved searches) above the tree, a thumbnail size slider
  // (0 = list, 1..100 = tile size) and the path of the selection in a footer. Saved in <project>/.cache/ProjectPanel.json.
  std::vector<std::string> projectFavFolders, projectFavSearches;
  int projectThumb = 25, projectThumbLast = 25;
  void LoadProjectPrefs();
  void SaveProjectPrefs() const;
  bool ToggleFavFolder(const std::string& folder);
  bool SaveFavSearch(const std::string& text);
  void RemoveFav(const std::string& kind, const std::string& value); // kind "folder" | "search"
  void SetProjectThumb(int v);                                        // the slider
  // The asset the Inspector shows (a Project item was clicked); "" = the selected objects. Selecting an object
  // in the Hierarchy or the Scene view goes back to the objects.
  const std::string& InspectedAsset() const { return inspectAsset_; }
  void InspectAsset(const std::string& path) { inspectAsset_ = path; needRebuild_ = true; }
  // Hierarchy folding (E-2). A click on a row's arrow folds or opens it (Alt: with everything under it); selecting
  // a hidden object opens its parents. Remembered per scene in foldsPath ("" = not saved: automated runs).
  void SetFolded(const std::string& id, bool folded, bool withChildren = false);
  // Hierarchy keys (E-4b, Unity's): Up / Down = previous / next row, Left = fold (or go to the parent), Right =
  // open (or go to the first child). The engine calls this when the Hierarchy was clicked last and no text field
  // has the keys. true = used.
  bool HierarchyKey(Key k);
  const std::string& OpenColorPicker() const { return openColor_; } // the colour field whose picker is open
  bool Folded(const std::string& id) const { return folded_.count(id) != 0; }
  std::string foldsPath;
  void LoadFolds();
  void SelectProjectFolder(const std::string& f) { projectFolder_ = f; projectSelected_.clear(); needProject_ = true; }
  AssetDatabase* assets = nullptr;
  bool SaveScene();                    // to scenePath
  // Unsaved changes: edits since the scene was opened or last saved (undoing back to the save still counts).
  bool Dirty() const { return bus.Revision() != savedRevision_; }
  void MarkDirty() { savedRevision_ = bus.Revision() - 1; } // a recovered backup is not the file on disk
  // Autosave (backup): the open scene to .cache/autosave/<file>.scene; the real file is only written by Save.
  // A backup left behind (crash, power cut) is offered back the next time that scene opens.
  std::string BackupPath() const;
  bool WriteBackup();
  void DeleteBackup();
  bool BackupNewerThanScene() const; // there is a backup, written after the scene file
  bool RecoverBackup();              // opens the backup in place of the file (still unsaved)
  // File > New Scene (2-6): replaces the open scene by a template (history starts over); the file is
  // Scenes/New Scene.scene next to the current one (numbered when taken) until saved.
  void NewScene(SceneTemplate t);
  // References (queue 2-5b, Assets/AssetRefs): on disk plus the open scene (as "열린 장면").
  std::vector<AssetRef> FindReferences(const std::string& assetPath);
  std::vector<std::string> FindUnused();
  std::vector<std::pair<std::string, std::string>> RefDocuments(); // the open scene and the other scenes on disk
  // Deletes the selected Project item (files and .meta to the recycle bin). In use somewhere and not `force`:
  // nothing happens, the panel shows the warning and the places, and a second press deletes.
  bool DeleteProjectItem(bool force = false);
  // Every reference to `from` becomes the same kind of name for `to`: the open scene through commands (one undo
  // step), the other project files on disk. Returns the number of references changed.
  int ReplaceReferences(const std::string& from, const std::string& to);
  // Renames the selected objects from a pattern (one undo step): '#' runs are numbers from 1 ("Tree_##" -> Tree_01,
  // Tree_02 ...), '*' is the current name ("Old_*", "*_LOD0"); anything else is the same name for all.
  int RenameSelection(const std::string& pattern);
  static std::string ApplyNamePattern(const std::string& pattern, const std::string& current, int number);
  enum class ProjectView { Files, References, Unused, Rules };
  // Asset rules (2-5d): loaded by the engine from <project>/ProjectSettings/AssetRules.json
  AssetRules assetRules;
  std::string assetRulesPath; // read again before each check (the file is outside the watched Assets folder)
  std::vector<AssetIssue> CheckAssetRules(const std::vector<std::string>* only = nullptr);
  size_t lastRuleIssues = 0; // found by the last check on save
  const std::string& ProjectFolder() const { return projectFolder_; }
  ProjectView projectView = ProjectView::Files; // what the Project panel lists under its tools
  void ShowProjectView(ProjectView v) { projectView = v; needProject_ = true; }
  // Prefabs (6-1, Scene/Prefab.h). CreatePrefab writes <folder>/<name>.prefab from the object and makes the object an
  // instance of it (one undo step); returns the asset path or "". AddPrefabInstance places one (addprefab command).
  // ApplyPrefab writes the instance's overrides into its prefab and rebuilds every instance; RevertPrefab puts the
  // prefab's value back (path "Component.field", or "" for every override of the instance; one undo step).
  std::string CreatePrefab(const std::string& id, const std::string& folder, const std::string& ext = ".prefab");
  std::string AddPrefabInstance(const std::string& prefab, const std::string& parent = {}, const Vec3* position = nullptr);
  bool ApplyPrefab(const std::string& id);
  bool RevertPrefab(const std::string& id, const std::string& path);
  void PrefabFilesChanged(const std::vector<std::string>& paths); // .prefab files changed on disk: instances follow
  bool IsOverridden(const std::string& id, const std::string& path) const { return overridden_.count(id + "|" + path) > 0; }
  void SelectProjectItem(const std::string& path) { projectSelected_ = path; needProject_ = true; }
  bool DeleteWarningShown() const { return !deleteWarning_.empty(); }
  std::string scenePath, sceneName = "Main";

  // Making objects and adding components (UI review B1: U2, U3). CreateObject adds one object of a kind (one undo
  // step, selected): "empty", "cube" / "sphere" / "plane" / "cylinder" / "cone", "light.directional" / "light.point" /
  // "light.spot", "camera", "postvolume", "reflectionprobe", "audio", "particles", "canvas", "ui.text", "ui.button".
  // parent "" = the top level; UI kinds go under the parent's canvas, else the first canvas, else a new one.
  struct CreateKind { const char* key; const char* label; const char* group; };
  static const std::vector<CreateKind>& CreateKinds();
  std::string CreateObject(const std::string& kind, const std::string& parent = {});
  // The Add Component list for the selection: every reflected component, grouped (UI review B1).
  static std::string ComponentGroup(const std::string& type);
  bool AddComponentToSelection(const std::string& type); // to every selected object that lacks it, one undo step
  void OpenCreateMenu(float x, float y, const std::string& parent);
  void OpenAddComponentMenu(float x, float y);
  void OpenHierarchyMenu(const std::string& id, float x, float y); // a row's right-click menu
  void DropScript(const std::string& assetPath, const std::string& objectId) { pendingLua_ = {assetPath, objectId}; } // applied in Update (.lua / .cs)
  std::pair<std::string, std::string> pendingLua_; // Project .lua dropped on a Hierarchy object: asset path, object
  std::pair<std::string, std::string> pendingPrefab_; // Project prefab dropped on the Hierarchy: asset path, parent object ("" = top level)
  const Shortcuts* shortcuts = nullptr; // for the keys shown in menus (set by the editor)

  // Text shown in an Inspector field <-> JSON value ("0, 1, 0" <-> [0,1,0], Knight.glb <-> "Knight.glb").
  static std::string ToDisplay(const std::string& json, FieldType type);   // also used by the project settings panel
  static std::string FromDisplay(const std::string& text, FieldType type);
  // BPROPERTY(ShowIf = ...): "flag", "!flag", "field == Value", "field != Value" (values as the Inspector shows them)
  static bool ShowIfPasses(const Component& c, const std::string& condition);

  // Search boxes (UI review B8): the Hierarchy (name, or t:Component), the Inspector (field names, English or Korean)
  // and the Project panel (file names in every folder, t:type) show only what matches.
  std::string hierarchySearch, inspectorSearch, projectSearch;
  // Details views (UX-3): 0 자주 쓰는 값 (the fields edited most), 1 바꾼 값 (differs from the default / the prefab), 2 전체.
  int inspectorView = 2;
  std::map<std::string, int> fieldUse_; // "Type.field" -> times the user committed a value (feeds view 0)
  // The component card's ⋯ menu (UI review B7): each acts on every selected object, one undo step.
  void OpenComponentMenu(const std::string& type, float x, float y);
  bool PasteComponent(const std::string& type);  // the copied values (CopyComponent) of the same type
  bool ApplyPreset(const std::string& type);     // the saved preset (SavePreset)
  bool ResetComponent(const std::string& type);  // every field back to the type's default
  bool RemoveComponent(const std::string& type); // not Transform
  // B15 (D1): a UIElement shows the fields its kind uses (a Text: text, font, align, colour; a Panel: colour, image, layout ...)
  static bool UIFieldShown(const Component& c, const std::string& field);
  static bool SearchMatches(const std::string& query, std::initializer_list<std::string_view> texts); // case-insensitive, every word

private:
  bool ForSelection(const std::string& label, const std::function<Command(const std::string& id)>& make); // one undo step
  uint64_t savedRevision_ = 0;
  void BuildSampleScene();
  void Rebuild();
  void Refresh();
  struct ChangedField { std::string path, label, before, after; std::function<void()> revert; };
  std::vector<ChangedField> ComputeChanged(SceneObject* o);
  std::string changedKey_; // the changed fields as last drawn (Details 바꾼 값)
  struct Binding { Widget* field; std::vector<std::string> targets; std::string path; FieldType type; };
  std::set<std::string> overridden_; // "id|Component.field" of the inspected instance that differ from the prefab (6-1)
  void UpdateOverrides();
  UIContext* ui_ = nullptr;
  Widget* hierarchy_ = nullptr;
  Widget* inspector_ = nullptr;
  Widget* history_ = nullptr;
  long long pendingJump_ = -1; // History row clicked: jump there in Update
  std::string moveSource_, moveTarget_; bool pendingMove_ = false; // Hierarchy drop, applied in Update
  void RebuildHistory();
  std::vector<Binding> bindings_;
  // 7-1: the inspected Animator's live rows while playing (state + one per graph variable), updated by Refresh
  std::vector<Widget*> animLive_;
  std::string animLiveId_;
  size_t animLiveParams_ = 0;
  std::set<std::string> playChanged_;
  std::unordered_map<std::string, bool> collapsed_; // Inspector card fold state by component type
  std::string selected_, pendingSelect_;
  std::vector<std::string> selection_;
  int pendingSelectMode_ = 0; // 0 replace, 1 toggle (Ctrl), 2 range (Shift)
  std::string clipType_, clipValue_; // copied component values
  void ApplySelection(const std::string& id, int mode);
  std::string DisplayFor(const std::vector<std::string>& targets, const std::string& path, FieldType type) const;
  static Command SetComp(const std::string& id, const std::string& type, const std::string& value);
  bool needRebuild_ = false, needRefresh_ = false, needProject_ = false;
  std::string deleteWarning_;                 // the item the last delete warned about (second press deletes)
  std::vector<AssetRef> shownRefs_;           // References view
  std::vector<std::string> shownUnused_;
  std::vector<AssetIssue> shownIssues_;      // Rules view
  AssetRuleChecker ruleChecker_;      // Unused view
  Widget* project_ = nullptr;
  std::string inspectAsset_;
  std::set<std::string> folded_;
  std::string openColor_; // E-4b: path of the colour field with the HSV picker under it
  float pickerHue_ = 0;   // kept while saturation is 0 (grey has no hue)
  std::string pendingFold_;
  bool pendingFoldAll_ = false;
  void SaveFolds() const;
  std::string FoldKey() const { return scenePath.empty() ? std::string("(sample)") : scenePath; }
  float lastProjectW_ = 0; // tiles per row follow the panel width
  void BuildMaterialParams(const AssetRecord& r); // the parameters of a .material / .matinst in the asset Inspector (5-2b)
  void BuildAssetInspector();
  bool PackageReadOnly(const std::vector<std::string>& files) const; // logs why
  std::string projectFolder_, projectSelected_; // current folder; selected item (path, or folder/stem of a C++ pair)
  std::string showIfState_; // which ShowIf fields are visible; a change rebuilds the Inspector
  std::string ShowIfState() const;
};
}
