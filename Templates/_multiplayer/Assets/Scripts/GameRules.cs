// The rules of the game: only the server runs them ([ServerOnly]; standalone Play counts as the server).
// 게임 규칙: 서버에서만 돕니다 ([ServerOnly], 혼자 하는 Play도 서버).
using Bidulgi;

namespace Game;

[ServerOnly]
public class GameRules : Behaviour {
  void Start() => Debug.Log($"rules: running on {Net.Mode}");
  void OnPlayerJoined(int player) => Debug.Log($"rules: player {player} joined ({Net.Players.Count} playing)");
  void OnPlayerLeft(int player) => Debug.Log($"rules: player {player} left");
}
