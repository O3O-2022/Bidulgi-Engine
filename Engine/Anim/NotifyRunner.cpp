#include "Anim/NotifyRunner.h"
#include "Audio/Audio.h"
#include "Core/Log.h"
#include "Scripting/BehaviourRunner.h"
#include "Scripting/DotNetHost.h"
#include "Vfx/VfxWorld.h"
#include <format>

namespace bdg {
namespace {
std::string Escape(std::string_view s) {
  std::string o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o;
}
}

void NotifyRunner::Note(std::string line) {
  if (log.size() >= 256) log.erase(log.begin());
  log.push_back(std::move(line));
}

void NotifyRunner::Dispatch(const std::vector<AnimationSystem::NotifyEvent>& notifies, const std::vector<AnimationSystem::MontageEvent>& montages,
                            BehaviourRunner* scripts) {
  using Phase = NotifyFire::Phase;
  using Kind = AnimNotify::Kind;
  const bool cs = scripts && scripts->Active();
  for (const AnimationSystem::NotifyEvent& e : notifies) {
    const AnimNotify& n = e.notify;
    switch (e.phase) {
      case Phase::Point: ++stats_.points; break;
      case Phase::Begin: ++stats_.begins; break;
      case Phase::Tick: ++stats_.ticks; break;
      case Phase::End: ++stats_.ends; break;
    }
    if (e.phase != Phase::Tick) Note(std::format("{} {} {}{}", NotifyPhaseName(e.phase), NotifyKindName(n.kind), n.Label(), n.bone.empty() ? "" : "@" + n.bone));
    const Vec3 pos{e.position.x, e.position.y, e.position.z};
    const std::string nameJson = std::format(R"({{"name":"{}"}})", Escape(n.name.empty() ? n.Label() : n.name));
    if (n.kind == Kind::Sound && e.phase != Phase::End && e.phase != Phase::Tick) {
      AudioPlay p;
      p.clip = n.asset;
      p.volume = n.volume;
      p.loop = e.phase == Phase::Begin;
      p.spatial = true;
      p.position = pos;
      std::string err;
      const uint32_t id = AudioSystem::Instance().Running() ? AudioSystem::Instance().Play(p, &err) : 0;
      if (id) ++stats_.soundsStarted;
      else {
        ++stats_.soundsFailed;
        LogWarn("animation: notify sound {}: {}", n.asset, err.empty() ? "audio is not running" : err);
      }
      if (e.phase == Phase::Begin) running_[e.key].sound = id;
    } else if (n.kind == Kind::Effect && (e.phase == Phase::Point || e.phase == Phase::Begin)) {
      std::string err;
      uint32_t id = 0;
      if (VfxWorld::Instance().Active())
        if (auto def = VfxWorld::Instance().Find(n.asset, &err)) id = VfxWorld::Instance().Play(def, e.position, e.rotation, 0, e.phase == Phase::Begin ? 1 : 0);
      if (id) ++stats_.effectsStarted;
      else {
        ++stats_.effectsFailed;
        LogWarn("animation: notify effect {}: {}", n.asset, err.empty() ? "effects are not running" : err);
      }
      if (e.phase == Phase::Begin) running_[e.key].effect = id;
    } else if (e.phase == Phase::Tick) {
      if (auto it = running_.find(e.key); it != running_.end()) { // follow the bone
        if (it->second.sound) AudioSystem::Instance().SetPosition(it->second.sound, pos);
        if (it->second.effect) VfxWorld::Instance().Move(it->second.effect, e.position, e.rotation);
      }
    }
    if (e.phase == Phase::End)
      if (auto it = running_.find(e.key); it != running_.end()) {
        if (it->second.sound) AudioSystem::Instance().Stop(it->second.sound);
        if (it->second.effect) VfxWorld::Instance().Stop(it->second.effect);
        running_.erase(it);
      }
    if (n.kind == Kind::Event && cs) {
      if (e.phase == Phase::Point) {
        if (!n.name.empty()) scripts->SendEvent(e.object, n.name.c_str(), nameJson); // the method of that name
        scripts->SendEvent(e.object, "OnAnimationEvent", nameJson);
        stats_.scriptCalls += 2;
      } else {
        if (e.phase != Phase::Tick) {
          scripts->SendEvent(e.object, e.phase == Phase::Begin ? "OnAnimNotifyBegin" : "OnAnimNotifyEnd", nameJson);
          ++stats_.scriptCalls;
        }
        // a C# AnimNotifyState class of that name (Bidulgi.AnimNotifyState): created at Begin, dropped after End
        if (!n.name.empty())
          DotNetHost::Instance().SendBehaviourEvent(0, (std::string("ns:") + NotifyPhaseName(e.phase)).c_str(),
                                                    std::format(R"({{"cls":"{}","object":"{}","key":"{}","dt":{},"duration":{}}})", Escape(n.name), Escape(e.object),
                                                                Escape(e.key), e.dt, n.duration));
      }
    }
  }
  for (const AnimationSystem::MontageEvent& m : montages) {
    ++(m.ended ? stats_.montageEnds : stats_.montageBlendOuts);
    Note(std::format("montage {} {}{}", m.ended ? "ended" : "blending out", m.montage, m.interrupted ? " (interrupted)" : ""));
    if (cs) {
      scripts->SendEvent(m.object, m.ended ? "OnMontageEnded" : "OnMontageBlendingOut",
                         std::format(R"({{"name":"{}","interrupted":{}}})", Escape(m.montage), m.interrupted ? "true" : "false"));
      ++stats_.scriptCalls;
    }
  }
}

void NotifyRunner::StopAll() {
  for (auto& [key, live] : running_) {
    if (live.sound) AudioSystem::Instance().Stop(live.sound);
    if (live.effect) VfxWorld::Instance().Stop(live.effect);
  }
  running_.clear();
}
}
