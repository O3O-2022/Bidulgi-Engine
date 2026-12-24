#pragma once
// Animation editing data (lane C, Docs/features/animation.md "애니메이션 편집"): what the Animation workspace's editor
// adds on top of an imported clip without touching its keys, and the notifies that fire along a timeline.
//
// `.animedit` (one per edited clip, found by its "model" + "clip"):
//   {"v":1, "model":"Models/Hero.gltf", "clip":"Wave",
//    "layers":[{"name":"Layer 1", "weight":1, "mute":false,
//               "tracks":[{"bone":"Head", "keys":[{"t":0.5, "pos":[0,0,0], "rot":[0,0.38,0,0.92]}]}]}],
//    "notifies":[{"kind":"sound", "t":0.2, "asset":"Audio/Swish.wav", "bone":"RightHand"},
//                {"kind":"effect", "t":0.3, "dur":0.4, "asset":"Fx/Trail.vfx", "bone":"RightHand"}]}
//
// Key layers are additive (Unreal's additive layer tracks): a key holds an offset (translation) and a delta
// rotation (local, applied after the source's) for one bone; keys interpolate (lerp / slerp) and hold before the
// first and after the last. Layers apply in order, each scaled by its weight; muted layers are skipped.
//
// `.anim` (a clip of its own, e.g. a layer baked into a new clip; the model's skeleton by bone names):
//   {"v":1, "model":"Models/Hero.gltf", "name":"WaveEdited", "duration":1.5,
//    "channels":[{"bone":"Head", "path":"rotation", "times":[0, 0.033, ...], "values":[[x,y,z,w], ...]}]}
//
// Notifies: duration 0 = a point notify (fires once when the timeline crosses it); duration > 0 = a notify state
// (Begin when entered, Tick every update while inside, End when left). NotifyTracker turns timeline moves into
// those calls; EndAll ends every active state (interrupted, blended out, stopped, looped, jumped).
#include "Anim/Skeleton.h"
#include <string>
#include <string_view>
#include <vector>

namespace bdg {
// ---- notifies (C-3, C-4) ----
struct AnimNotify {
  enum class Kind { Event, Sound, Effect, Window };
  Kind kind = Kind::Event;
  std::string name;  // Event: the C# method called (point) / notify name or AnimNotifyState class (state); Window: its name
  std::string asset; // Sound: audio clip; Effect: effect asset
  std::string bone;  // Sound / Effect: where (empty = the object); an Effect state follows the bone
  float time = 0;    // seconds on the timeline it belongs to (clip or montage)
  float duration = 0; // > 0: a notify state
  float volume = 1.f;
  int track = 0;     // timeline row in the editor
  bool IsState() const { return duration > 0; }
  float End() const { return time + duration; }
  std::string Label() const; // what the timeline shows: name, else the asset's file name, else the kind
};
const char* NotifyKindName(AnimNotify::Kind k); // "event", "sound", "effect", "window"
bool ParseNotifyKind(std::string_view s, AnimNotify::Kind& out);

struct NotifyFire {
  enum class Phase { Point, Begin, Tick, End };
  Phase phase = Phase::Point;
  int index = -1; // into the notify list
  float dt = 0;   // Tick: seconds since the last update
};
const char* NotifyPhaseName(NotifyFire::Phase p); // "point", "begin", "tick", "end"

class NotifyTracker {
public:
  // The timeline moved forward over [from, to] (no wrap or jump inside). first: a point at exactly `from` fires too
  // (start of play, after a jump). Fires come out in timeline order; a state passed over in one step begins and ends.
  void Advance(const std::vector<AnimNotify>& list, float from, float to, bool first, float dt, std::vector<NotifyFire>& out);
  void EndAll(std::vector<NotifyFire>& out); // every active state ends (latest begun last)
  bool Active(int index) const;
  const std::vector<int>& ActiveStates() const { return active_; }

private:
  std::vector<int> active_;
};

// ---- additive key layers (C-1) ----
struct AnimKey {
  float time = 0;
  glm::vec3 t{0.f};             // added to the bone's local translation
  glm::quat r{1.f, 0.f, 0.f, 0.f}; // local rotation = source * r
};
struct AnimKeyTrack {
  std::string bone;
  std::vector<AnimKey> keys; // ascending time
  void Set(const AnimKey& k, float eps = 1e-4f); // replaces a key within eps of k.time
  bool Remove(float time, float eps = 1e-4f);
  void Sample(float time, glm::vec3& t, glm::quat& r) const;
};
struct AnimKeyLayer {
  std::string name = "Layer 1";
  float weight = 1.f;
  bool mute = false;
  std::vector<AnimKeyTrack> tracks;
  AnimKeyTrack* Track(std::string_view bone, bool create);
  const AnimKeyTrack* Track(std::string_view bone) const;
  size_t KeyCount() const;
};

// A float curve along the clip (7-1b): "curves":[{"name":"FootIK", "keys":[[0,1],[0.4,0],[0.6,0],[1,1]]}]. While the
// clip plays its value is a graph variable "curve:<name>" (IK nodes' alpha, layer weights).
struct AnimCurve {
  std::string name;
  std::vector<glm::vec2> keys; // (time, value), ascending time
  float Sample(float time) const; // linear, held before the first and after the last key; 0 when empty
};
struct AnimClipEdit { // one .animedit
  std::string model, clip;
  std::vector<AnimKeyLayer> layers;
  std::vector<AnimNotify> notifies;
  std::vector<std::string> trackNames; // notify track names in the editor ("tracks"; missing: "Notify N")
  std::vector<AnimCurve> curves;
  bool Empty() const { return layers.empty() && notifies.empty() && curves.empty(); }
  const AnimCurve* Curve(std::string_view name) const;
};
bool ParseAnimEdit(std::string_view json, AnimClipEdit& out, std::string* error = nullptr);
std::string WriteAnimEdit(const AnimClipEdit& e);
bool ParseNotifies(const void* yyjsonArray, std::vector<AnimNotify>& out); // shared with .montage (yyjson_val*)
std::string WriteNotifies(const std::vector<AnimNotify>& list);           // a JSON array
void ParseTrackNames(const void* yyjsonArray, std::vector<std::string>& out);
std::string WriteTrackNames(const std::vector<std::string>& names);       // ", \"tracks\":[...]" or "" when none

// q^e for a unit quaternion (shortest path): QuatPow(q, 0.5) is half the rotation.
glm::quat QuatPow(glm::quat q, float e);
// The layers (all of them, or only those before `upTo`) over a pose sampled from the source clip at `time`.
void ApplyKeyLayers(const Skeleton& sk, const std::vector<AnimKeyLayer>& layers, float time, LocalPose& pose, int upTo = -1);
// Source clip at `time` with every unmuted layer (rest pose for joints neither moves).
void SampleEdited(const Skeleton& sk, const AnimClip& clip, const AnimClipEdit* edit, float time, LocalPose& pose);
// The key layer `layer` needs at `time` so joint `joint` ends at the local transform (targetT, targetR) with the
// other layers as they are (the key "Add Key" stores after a gizmo drag).
AnimKey SolveLayerKey(const Skeleton& sk, const AnimClip& clip, const std::vector<AnimKeyLayer>& layers, int layer, int joint, float time,
                      const glm::vec3& targetT, const glm::quat& targetR);
// A new clip: the source with the unmuted layers baked in, sampled at `fps` (plus the last frame), for every joint
// the clip or a layer moves.
AnimClip BakeKeyLayers(const Skeleton& sk, const AnimClip& src, const std::vector<AnimKeyLayer>& layers, float fps, const std::string& name);

bool ParseAnimClipFile(std::string_view json, const Skeleton& sk, AnimClip& out, std::string* model = nullptr, std::string* error = nullptr);
std::string WriteAnimClipFile(const AnimClip& clip, const Skeleton& sk, const std::string& model);
}
