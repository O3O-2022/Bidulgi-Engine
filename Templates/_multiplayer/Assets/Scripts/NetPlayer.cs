// One player (the GameMode copies "PlayerProto" for everyone who joins and makes them its owner).
// 플레이어 하나 (GameMode가 접속한 사람마다 PlayerProto를 복사해 주인으로 정함).
//
// The owner moves it at once (prediction); NetworkTransform sends the moves and the server accepts them up to its
// maxSpeed, then everyone else sees them. 주인이 바로 움직이고, 서버가 확인한 뒤 다른 사람에게 보입니다.
using System.Numerics;
using Bidulgi;

namespace Game;

public class NetPlayer : Behaviour {
  [Edit, Tooltip("Metres per second 이동 속도")] float speed = 5;

  void Update() {
    if (gameObject.Name == "PlayerProto" || !IsOwner) return; // the template copy, or someone else's player
    Vector2 m = Input.Value<Vector2>("Move");
    if (m.LengthSquared() > 0) transform.Position += new Vector3(m.X, 0, -m.Y) * speed * Time.deltaTime;
  }
}
