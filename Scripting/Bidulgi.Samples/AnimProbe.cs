// Animation sample (queue 7-1): drives an Animator with the easy API. After `runAfter` seconds it sets the graph's
// Speed variable (the Idle -> Run transition cross-fades), optionally fires the Jump trigger later, and counts the
// events the graph sends (OnAnimationEvent). With dieAfter it "dies": its Ragdoll goes limp (7-1b, switch to ragdoll
// on death). The BDG_ANIM_TEST / BDG_IK_TEST checks and the built player read what it logs.
using Bidulgi;

namespace Bidulgi.Samples;

public class AnimProbe : Behaviour {
  [Edit, Tooltip("Seconds before SetFloat(\"Speed\", speed)")] public float runAfter = 0.5f;
  [Edit] public float speed = 3f;
  [Edit, Tooltip("Seconds after that before SetTrigger(\"Jump\") (0 = never)")] public float jumpAfter = 0f;
  [Edit, Tooltip("Animation events received (set by the script)")] public int events;
  [Edit, Tooltip("The last event's name (set by the script)")] public string lastEvent = "";
  [Edit, Tooltip("Seconds before Ragdoll.Activate() (0 = never)")] public float dieAfter = 0f;
  [Edit, Tooltip("A .montage played with PlayMontage after montageAfter seconds (empty = none; lane C)")] public string montage = "";
  [Edit] public float montageAfter = 0.2f;
  [Edit, Tooltip("Notify states begun / ended, montages ended (set by the script)")] public int notifyBegins, notifyEnds, montagesEnded;

  Animator? animator;
  float time;
  bool ran, jumped, sawRun, died, montaged;

  void Start() {
    animator = Get<Animator>();
    if (animator == null) Debug.LogWarning($"anim probe: {gameObject.Id} has no Animator");
  }

  void Update() {
    if (animator == null) return;
    time += Time.deltaTime;
    if (!ran && time >= runAfter) {
      animator.SetFloat("Speed", speed);
      ran = true;
      Debug.Log($"anim probe: Speed={speed} at {time:0.00} s");
    }
    if (ran && jumpAfter > 0 && !jumped && time >= runAfter + jumpAfter) {
      animator.SetTrigger("Jump");
      jumped = true;
    }
    if (animator.CurrentState() == "Run") sawRun = true;
    if (montage.Length > 0 && !montaged && time >= montageAfter) {
      montaged = true;
      animator.PlayMontage(montage, 1f, "");
      Debug.Log($"anim probe: PlayMontage {montage} at {time:0.00} s");
    }
    if (dieAfter > 0 && !died && time >= dieAfter) {
      died = true;
      GetComponent<Ragdoll>()?.Activate();
      Debug.Log($"anim probe: {gameObject.Id} died at {time:0.00} s");
    }
  }

  void OnAnimationEvent(string name) {
    ++events;
    lastEvent = name;
    if (events <= 3) Debug.Log($"anim probe: event {name} at {time:0.00} s");
  }

  // lane C: notify states (OnAnimNotifyBegin / End) and montage events
  void OnAnimNotifyBegin(string name) => ++notifyBegins;
  void OnAnimNotifyEnd(string name) => ++notifyEnds;
  void OnMontageEnded(string name, bool interrupted) {
    ++montagesEnded;
    Debug.Log($"anim probe: montage ended {name} interrupted={(interrupted ? 1 : 0)} notify={notifyBegins}/{notifyEnds}");
  }

  void OnDestroy() => Debug.Log($"anim probe: run={(sawRun ? 1 : 0)} events={events} last={lastEvent}");
}

// A custom notify state (lane C): an "event" notify state named "SwordTrail" on a clip or montage timeline creates one
// of these for its duration. End always comes, also when the montage is interrupted or play stops.
public class SwordTrail : AnimNotifyState {
  float lit;
  public override void NotifyBegin() => Debug.Log($"notify state: SwordTrail begin on {gameObject.Id} ({Duration:0.00} s)");
  public override void NotifyTick(float dt) => lit += dt;
  public override void NotifyEnd() => Debug.Log($"notify state: SwordTrail end on {gameObject.Id} after {lit:0.00} s");
}
