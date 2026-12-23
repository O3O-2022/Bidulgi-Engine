// What a player sees: runs wherever there is a screen ([ClientOnly]: clients, the listen-server host and standalone
// Play; not a dedicated server). Logs once when another player is seen moving.
// 화면 쪽 코드: 화면이 있는 곳에서만 돕니다 ([ClientOnly], 전용 서버 제외). 다른 플레이어가 움직이면 한 번 기록.
using System.Numerics;
using Bidulgi;

namespace Game;

[ClientOnly]
public class PlayerView : Behaviour {
  Vector3 first;
  bool started, told;

  void Update() {
    if (gameObject.Name == "PlayerProto" || IsOwner || told) return; // only other people's players
    Vector3 p = transform.Position;
    if (!started) { started = true; first = p; return; }
    if (Vector3.Distance(p, first) > 1) {
      told = true;
      Debug.Log($"view: {gameObject.Name} moved (seen by player {Net.LocalPlayer} on {Net.Mode})");
    }
  }
}
