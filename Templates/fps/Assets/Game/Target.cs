// A target: when a bullet hits it, it is knocked back, throws sparks and gold chips (Assets/Effects/Spark.vfx,
// Debris.vfx), plays a sound, scores, and disappears a moment later — some with an explosion (Explosion.vfx).
// 표적: 총알에 맞으면 밀려나고, 불꽃과 금 조각이 튀고, 점수를 올리고, 잠시 뒤 사라집니다. 몇 개는 터집니다.
using System.Numerics;
using Bidulgi;

namespace FpsGame;

public class Target : Behaviour {
  [Edit, Range(1, 100), Tooltip("Points for hitting it 점수")] int points = 1;
  [Edit, Range(0, 10), Tooltip("Seconds it stays after the hit 맞은 뒤 남는 시간")] float removeAfter = 1.5f;

  [Edit, Tooltip("It blows up when it goes 사라질 때 터짐")] bool explodes;

  [Auto] Rigidbody? body = null;
  bool hit;

  public void Hit(Projectile bullet, Collision c) {
    if (hit) return;
    hit = true;
    // c.normal points away from the bullet: the push direction. normal = 총알 반대쪽 = 밀리는 방향
    body?.AddImpulse((c.normal + new Vector3(0, 0.3f, 0)) * bullet.Impulse);
    Vfx.Play("Spark", c.point); // particles (Assets/Effects/Spark.vfx) 파티클
    Vfx.Play("Debris", c.point).Set("tint", new Vector4(1, 0.72f, 0.22f, 1)); // the chips take the target's gold 금색 조각
    Audio.Play("Audio/Hit.wav", at: c.point);
    ScoreKeeper.Add(points, gameObject.Name);
    After(removeAfter, () => {
      if (explodes) Vfx.Play("Explosion", transform.Position);
      Destroy(gameObject);
    });
  }
}
