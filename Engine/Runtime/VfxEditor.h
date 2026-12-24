#pragma once
// The VFX editor (queue 6-VFX P-2, Docs/features/particles.md): a tab beside the Scene view (opened from 창 › VFX,
// the command palette or by picking a .vfx in Project). Left: the module stack (emitters, then stages in order, one
// module per row with its on/off box; drag to reorder, "+" to add, right-click for more). Middle: a live preview with
// play / pause / one step / restart / speed and the particle budget bar. Right: the selected emitter or module, with
// the life-curve and gradient editors. Every edit rewrites the .vfx text with one "animasset" command (Ctrl+Z/Y);
// lines that were not edited stay byte for byte, unknown modules are kept.
#include "VFX/VfxRender.h"
#include "Platform/Window.h"
#include "Render3D/Renderer3D.h"
#include "VFX/VfxAsset.h"
#include "VFX/VfxWorld.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class RHI;
class UIContext;
struct Widget;

class VfxEditor {
public:
  std::string path;   // the open .vfx (Assets-relative; "" = none)
  int emitter = 0;    // selected emitter
  int module = -1;    // selected module in it (-1 = the emitter itself)
  bool playing = true;
  float speed = 1;
  std::string status;
  std::function<void()> openTab; // brings the VFX tab forward (set by the editor)
  std::function<void(const std::string& key)> editGraph; // "편집" on a Custom module: the graph screen (VfxGraphDoc key)

  void InstallPanel(Widget& dock, std::function<EditorModel*()> model);
  // Once a frame: keeps the tab, follows the Project selection, steps the preview, rebuilds the details.
  void Tick(EditorModel& model, Widget& dock, UIContext& ui, double dt);
  void Render(RHI& rhi, float scale); // the preview picture (while the panel is shown)
  // The effect's picture for another screen (the graph of one of its modules), stepped here while the tab is hidden.
  TextureHandle PreviewFor(EditorModel& model, RHI& rhi, const std::string& vfxPath, int32_t w, int32_t h, float yaw, float pitch, float zoom, double dt);
  void Shutdown(RHI& rhi);
  void HandleEvents(std::vector<InputEvent>& events, EditorModel& model, UIContext& ui, bool textFocused);
  bool Shown() const;
  bool Animating() const { return Shown() && (playing || dragging_); }

  // What the controls do (tests call them too). False: nothing open or a bad index.
  bool Open(EditorModel& model, const std::string& vfxPath);
  std::string NewEffect(EditorModel& model, const std::string& name = {}); // Effects/<name>.vfx with no emitters
  bool AddEmitter(EditorModel& model, const std::string& name = {});
  bool RemoveEmitter(EditorModel& model, int e);
  bool AddModule(EditorModel& model, int e, vfx::Kind k);
  bool RemoveModule(EditorModel& model, int e, int m);
  bool ToggleModule(EditorModel& model, int e, int m);
  bool MoveModule(EditorModel& model, int e, int from, int to); // `to` in the same stage
  // Edits of a module / an emitter (the details panel's commits).
  bool EditModule(EditorModel& model, int e, int m, const std::function<void(vfx::Module&)>& change, const std::string& label);
  bool EditEmitter(EditorModel& model, int e, const std::function<void(vfx::EmitterDef&)>& change, const std::string& label);
  void Restart();
  void Advance(float seconds); // the preview stepped on by a fixed amount (tests: frames may be much shorter than 1/60 s)

  // Queries and test hooks
  std::shared_ptr<const vfx::EffectDef> Doc() const;
  std::vector<std::string> Effects() const;
  size_t PreviewAlive() const { return preview_.Alive(); }
  double PreviewMs() const { return simMs_; }
  bool ControlCenter(const std::string& name, float& x, float& y) const; // UI units, last draw
  bool Fits(std::string* why = nullptr) const;
  bool RowPoint(int e, int m, bool onBox, float& x, float& y) const; // a stack row (m = -1: the emitter); onBox: its on/off box
  bool CurvePoint(float t, float v01, float& x, float& y) const;     // inside the curve / gradient box (v01 from the bottom)
  bool ReadPreview(RHI& rhi, int32_t& w, int32_t& h, std::vector<uint8_t>& rgba) const; // bottom-up rows

private:
  struct Control { std::string name, tip; float x, y, w, h; };
  struct Row { int emitter, module; int stage; float x, y, w, h; }; // module -1: emitter row; -2: a stage header
  enum class Drag { None, Row, Orbit, CurveKey, GradientKey };

  bool Change(EditorModel& model, const std::function<void(vfx::EffectDef&)>& f, const std::string& label);
  bool WriteDoc(EditorModel& model, const vfx::EffectDef& d, const std::string& label);
  void Sync();             // the preview effect follows the document
  void Step(double dt);    // the preview simulation
  bool RenderTo(RHI& rhi, RenderTargetHandle target, int32_t w, int32_t h, float yaw, float pitch, float dist);
  void DrawStack(Widget& w, UIContext& ui);
  void DrawView(Widget& w, UIContext& ui);
  void DrawCurve(Widget& w, UIContext& ui);
  void BuildDetails(EditorModel& model, UIContext& ui);
  void Press(const std::string& name, EditorModel& model, UIContext& ui);
  void OpenEffectMenu(EditorModel& model, UIContext& ui, float x, float y);
  void OpenModuleMenu(EditorModel& model, UIContext& ui, float x, float y, int e, int stage);
  bool HandleMouse(const InputEvent& ev, EditorModel& model, UIContext& ui);
  bool GraphMouse(const InputEvent& ev, EditorModel& model, UIContext& ui);
  const vfx::Module* Selected() const;

  std::function<EditorModel*()> modelOf_;
  Widget* panel_ = nullptr;
  Widget* stack_ = nullptr;
  Widget* view_ = nullptr;
  Widget* details_ = nullptr;
  std::string detailsKey_;
  std::vector<Control> controls_;
  std::vector<Row> rows_;
  float scroll_ = 0, stackContent_ = 0;
  float yaw_ = 30, pitch_ = -12, dist_ = 5, mouseX_ = -1, mouseY_ = -1, hoverTime_ = 0;
  std::string hover_, projectSeen_;
  Drag drag_ = Drag::None;
  bool dragging_ = false, detailsToggle_ = false;
  int dragRow_ = -1, dropIndex_ = -1, dragKey_ = -1, key_ = 0; // key_: the selected curve / gradient key
  float dragStartY_ = 0, lastX_ = 0, lastY_ = 0;
  std::vector<std::pair<float, float>> curveWork_;         // while dragging a key (written on release)
  std::vector<std::pair<float, glm::vec4>> gradientWork_;
  float gx_ = 0, gy_ = 0, gw_ = 0, gh_ = 0, curveMax_ = 1; // the curve / gradient box on screen

  mutable std::shared_ptr<vfx::EffectDef> doc_;
  mutable uint64_t docRev_ = 0;
  mutable std::string docPath_;

  VfxWorld preview_;
  uint32_t instance_ = 0;
  const vfx::EffectDef* played_ = nullptr;
  float restartIn_ = 0;
  double simMs_ = 0;

  std::unique_ptr<Renderer3D> r3d_;
  RenderTargetHandle rt_, other_; // other_: PreviewFor's
  int32_t rtW_ = 0, rtH_ = 0, otherW_ = 0, otherH_ = 0;
  RHI* rhi_ = nullptr;
  Mesh3D ground_;
  VfxMeshes meshes_; // Mesh particles
};

} // namespace bdg
