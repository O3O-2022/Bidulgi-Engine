// Sequences (queue 7-2, Docs/features/sequencer.md): play a cutscene from a script. The object needs a SequencePlayer
// component (its `sequence` is the .sequence to play); its Behaviours hear OnSequenceFinished(string sequence) when a
// sequence that does not loop reaches its end.
//
//   Sequence.Play(director);            // from the start (or on from a pause)
//   Sequence.SetTime(director, 2.5f);   // jump (sections that start there fire again)
//   void OnSequenceFinished(string sequence) => Debug.Log($"{sequence} done");
namespace Bidulgi;

public static class Sequence {
  public static void Play(GameObject player) => Of(player)?.Play();
  public static void Stop(GameObject player) => Of(player)?.Stop();   // back to the start
  public static void Pause(GameObject player) => Of(player)?.Pause();
  public static void SetTime(GameObject player, float seconds) => Of(player)?.SetTime(seconds);
  public static bool IsPlaying(GameObject player) => Of(player)?.IsPlaying() ?? false;
  public static float GetTime(GameObject player) => Of(player)?.GetTime() ?? 0f;

  static SequencePlayer? Of(GameObject player) {
    SequencePlayer? p = player.GetComponent<SequencePlayer>();
    if (p == null) Debug.LogWarning($"Sequence: {player.Id} has no SequencePlayer");
    return p;
  }
}
