#pragma once
// Sequences (queue 7-2, Docs/features/sequencer.md; Unreal's Level Sequence): a `.sequence` asset (JSONL) of tracks
// bound to scene objects, evaluated at a time to drive the scene for cutscenes and scripted events.
//
//   {"sequence":1, "length":6, "fps":30}
//   {"track":"transform", "object":"hero", "channels":[{"ch":"pos.x", "keys":[[0,0,"auto"],[2,3,"bezier",1.5,0]]}, ...]}
//   {"track":"field", "object":"lamp", "field":"Light.intensity", "value":"number", "channels":[{"ch":"value", "keys":[...]}]}
//   {"track":"anim", "object":"hero", "sections":[{"start":0, "end":2, "asset":"Wave"}]}            clip, or a .montage
//   {"track":"audio", "object":"hero", "sections":[{"start":1, "end":2, "asset":"Audio/Swish.wav"}]}
//   {"track":"effect", "object":"hero", "sections":[{"start":1, "end":1.5, "asset":"Fx/Spark.vfx"}]}
//   {"track":"camera", "sections":[{"start":0, "end":3, "target":"camA"}, {"start":3, "end":6, "target":"camB", "blend":0.5}]}
//   {"track":"event", "object":"door", "sections":[{"start":2.5, "end":2.5, "name":"Open"}]}           C# / Graph by name
//   {"track":"sub", "sections":[{"start":4, "end":6, "asset":"Cutscenes/Outro.sequence", "offset":0}]}
//
// Keys: [time, value, interp, inTangent, outTangent]; interp of a key shapes the segment after it: auto (smooth,
// flat at the ends and at peaks, no overshoot), linear, constant (step), bezier (the tangents as written, value per
// second). Transform channels: pos.x pos.y pos.z rot.x rot.y rot.z scl.x scl.y scl.z (rotation in degrees, like the
// Transform); a channel without keys keeps the object's own value.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace bdg {
enum class KeyInterp { Auto, Linear, Constant, Bezier };
const char* InterpName(KeyInterp k);
bool ParseInterp(std::string_view s, KeyInterp& out);

struct CurveKey {
  float t = 0, v = 0;
  KeyInterp interp = KeyInterp::Auto;
  float inTan = 0, outTan = 0; // value per second (auto keys: computed)
};
struct Curve {
  std::vector<CurveKey> keys; // ascending time
  void Set(CurveKey k, float eps = 1e-4f); // replaces a key within eps (keeping its interp and tangents)
  bool Remove(float t, float eps = 1e-4f);
  void AutoTangents();        // the auto keys' tangents from their neighbours
  float Eval(float t) const;  // held before the first and after the last key
  bool Empty() const { return keys.empty(); }
};

struct SeqSection {
  float start = 0, end = 0;
  std::string asset;  // anim: clip name or .montage; audio: clip; effect: .vfx; sub: .sequence
  std::string name;   // event: the method / graph event called
  std::string target; // camera: the camera object
  float blend = 0;    // camera: seconds blended in from the previous cut; anim: cross-fade
  float offset = 0;   // sub / anim: time into the asset at the section's start
};

struct SeqTrack {
  enum class Kind { Transform, Field, Anim, Audio, Effect, Camera, Event, Sub, Path }; // Path: along a spline (6-5c)
  Kind kind = Kind::Transform;
  std::string object;        // bound scene object (camera / sub: none)
  std::string field;         // Field: "Component.field" path
  std::string value = "number"; // Field: number, bool or array
  std::string name;          // shown in the editor ("" = from the binding)
  bool mute = false;
  std::vector<std::string> channels;
  std::vector<Curve> curves; // per channel
  std::vector<SeqSection> sections;
  bool Keyed() const { return kind == Kind::Transform || kind == Kind::Field; }
};
const char* TrackKindName(SeqTrack::Kind k); // "transform", "field", "anim", "audio", "effect", "camera", "event", "sub", "path"
bool ParseTrackKind(std::string_view s, SeqTrack::Kind& out);
SeqTrack MakeTransformTrack(const std::string& object);
SeqTrack MakeFieldTrack(const std::string& object, const std::string& field, const std::string& currentJson); // channels from the value

struct SequenceDef {
  float length = 5, fps = 30;
  std::vector<SeqTrack> tracks;
};
bool ParseSequence(std::string_view jsonl, SequenceDef& out, std::string* error = nullptr);
std::string WriteSequence(const SequenceDef& s);

// ---- evaluation ----
using SequenceLoader = std::function<const SequenceDef*(const std::string& path)>; // sub-sequences (null: none)
struct SeqWrite { std::string object, path, json; };
// Keyed values at t: one write per keyed track and path. current(object, path) gives the object's value now (JSON)
// for channels without keys. Sub-sequences add theirs (local time), at most 4 deep.
void EvalKeyed(const SequenceDef& s, float t, const std::function<std::string(const std::string&, const std::string&)>& current,
               std::vector<SeqWrite>& out, const SequenceLoader& load = {}, int depth = 0);
struct SeqCut {
  std::string camera, from; // the cut's camera and the one before it ("" = none)
  float blend = 1;          // 0..1 from `from` to `camera`
  bool Valid() const { return !camera.empty(); }
};
SeqCut EvalCamera(const SequenceDef& s, float t, const SequenceLoader& load = {}, int depth = 0);
// Sections that start inside (t0, t1] (and at t0 when first): events, sounds, effects, animations.
struct SeqFire {
  SeqTrack::Kind kind;
  std::string object;
  SeqSection section; // times in the top sequence's time
};
void CrossedSections(const SequenceDef& s, float t0, float t1, bool first, std::vector<SeqFire>& out, const SequenceLoader& load = {}, int depth = 0,
                     float shift = 0);
// The anim sections playing at t (for posing in the editor): object, asset, time into the asset.
struct SeqAnimAt { std::string object, asset; float time = 0; };
void EvalAnims(const SequenceDef& s, float t, std::vector<SeqAnimAt>& out, const SequenceLoader& load = {}, int depth = 0);
// Path tracks (6-5c, camera paths): the object rides the section's spline (target) from its start (at the section's
// start) to its end (at the section's end) and stays there until the next section. u: 0..1 along the spline.
struct SeqPathAt { std::string object, spline; float u = 0; };
void EvalPaths(const SequenceDef& s, float t, std::vector<SeqPathAt>& out, const SequenceLoader& load = {}, int depth = 0);

// JSON helpers shared with the applier
std::vector<float> JsonNumbers(std::string_view json); // 1.5 -> {1.5}; true -> {1}; [1,2,3] -> {1,2,3}
std::string JsonFromNumbers(const std::vector<float>& v, const std::string& kind); // kind: number / bool / array
}
