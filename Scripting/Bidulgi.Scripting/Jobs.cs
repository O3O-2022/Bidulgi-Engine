// Multithreaded game code (queue 4-6c), Docs/architecture/scripting.md#멀티스레드:
//
//   Jobs.ParallelFor(bullets.Length, i => pos[i] += vel[i] * dt);   // split over the cores; returns when all are done
//   var a = Jobs.Run(BuildGrid);  var b = Jobs.Run(BakeCovers, a);    // b starts after a
//   Jobs.Wait(b);
//   var path = await RunOnWorker(() => FindPath(from, to));           // a Behaviour: back on the game thread
//
// Work on a worker must not touch the scene: engine calls from there fail with a "game-thread-only" error instead of
// corrupting it. Shuffle mode (Jobs.Shuffle = seed, or BDG_JOBS_SHUFFLE=seed) runs ParallelFor's indices in a seeded
// random order, to shake out code that depends on the order.
using System;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;

namespace Bidulgi;

// A job started with Jobs.Run: pass it as `after` to start another job when it is done.
public readonly struct JobHandle {
  internal readonly Task? Task;
  internal JobHandle(Task t) { Task = t; }
  public bool IsDone => Task == null || Task.IsCompleted;
}

public static class Jobs {
  static long s_calls;
  // threads besides the game thread (cores - 1, at least 1)
  public static int Workers => Math.Max(1, Environment.ProcessorCount - 1);
  // 0 = in order; another number: ParallelFor's indices in a random order made from it (the same each run)
  public static ulong Shuffle { get; set; } = ulong.TryParse(Environment.GetEnvironmentVariable("BDG_JOBS_SHUFFLE"), out ulong s) ? s : 0;

  public static void ParallelFor(int count, Action<int> body) {
    if (count <= 0) return;
    var options = new ParallelOptions { MaxDegreeOfParallelism = Workers + 1 };
    if (Shuffle == 0) { Parallel.For(0, count, options, body); return; }
    int[] order = Enumerable.Range(0, count).ToArray();
    ulong state = Shuffle * 31 + (ulong)Interlocked.Increment(ref s_calls);
    for (int i = count - 1; i > 0; --i) {
      int j = (int)(SplitMix(ref state) % (ulong)(i + 1));
      (order[i], order[j]) = (order[j], order[i]);
    }
    Parallel.For(0, count, options, i => body(order[i]));
  }

  public static JobHandle Run(Action work, params JobHandle[] after) {
    Task[] before = after.Where(h => h.Task != null).Select(h => h.Task!).ToArray();
    Task t = before.Length == 0
      ? Task.Run(work)
      : Task.WhenAll(before).ContinueWith(_ => work(), CancellationToken.None, TaskContinuationOptions.None, TaskScheduler.Default);
    return new JobHandle(t);
  }

  // Blocks until the job is done; rethrows what it threw.
  public static void Wait(JobHandle job) => job.Task?.GetAwaiter().GetResult();

  static ulong SplitMix(ref ulong s) {
    ulong z = s += 0x9E3779B97F4A7C15ul;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ul;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBul;
    return z ^ (z >> 31);
  }
}
