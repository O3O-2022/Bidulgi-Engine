// Player settings and subtitles (1.0 game basics, Docs/features/easy-api.md). The settings are per user and game
// (%APPDATA%/<company>/<name>/Settings/settings.json) and apply at start; a settings menu made in the UI designer
// reads and writes them by key. Keys: graphics.quality / resolution / windowMode / vsync / frameLimit, audio.master /
// music / effects / voice, controls.sensitivity / invertY, language, access.subtitleSize / colorBlind / uiScale,
// graphics.rayShadows / rayReflections / rayIndirect ("Default", "On", "Off").
using System.Collections.Generic;
using System.Text.Json.Nodes;

namespace Bidulgi;

public static class Settings {
  public static T Get<T>(string key, T fallback = default!) {
    JsonNode? n = Engine.Request(new JsonObject { ["op"] = "settings.get", ["key"] = key });
    return n is null ? fallback : n.GetValue<T>();
  }
  public static void Set<T>(string key, T value) =>
    Engine.Request(new JsonObject { ["op"] = "settings.set", ["key"] = key, ["value"] = JsonValue.Create(value) });
  /// <summary>Makes the values count now: volumes, key bindings, window mode / size, vsync, frame limit, quality.</summary>
  public static void Apply() => Engine.Request(new JsonObject { ["op"] = "settings.apply" });
  /// <summary>Can this PC show what the setting turns on? False for the ray traced effects (graphics.rayShadows /
  /// rayReflections / rayIndirect) without a ray tracing GPU, and for unknown keys: grey those out in a menu.</summary>
  public static bool IsSupported(string key) =>
    Engine.Request(new JsonObject { ["op"] = "settings.supported", ["key"] = key })?.GetValue<bool>() ?? false;
  public static bool Save() => Engine.Request(new JsonObject { ["op"] = "settings.save" })?.GetValue<bool>() ?? false;
  public static void Reset() => Engine.Request(new JsonObject { ["op"] = "settings.reset" });
  public static List<string> Resolutions() => Strings(Engine.Request(new JsonObject { ["op"] = "settings.resolutions" }));
  public static List<string> Choices(string key) => Strings(Engine.Request(new JsonObject { ["op"] = "settings.choices", ["key"] = key }));
  // Rebinding: Rebind starts listening for the next key / mouse button / pad button (Escape cancels); RebindState says
  // when it came; RebindCommit makes it the action's key and returns the actions that had it (empty = no conflict).
  public static void Rebind(string action) => Engine.Request(new JsonObject { ["op"] = "rebind.begin" });
  public static void RebindCancel() => Engine.Request(new JsonObject { ["op"] = "rebind.cancel" });
  public static (bool waiting, string key) RebindState() {
    JsonNode? n = Engine.Request(new JsonObject { ["op"] = "rebind.state" });
    return (n?["waiting"]?.GetValue<bool>() ?? false, n?["key"]?.GetValue<string>() ?? "");
  }
  public static List<string> RebindCommit(string action) =>
    Strings(Engine.Request(new JsonObject { ["op"] = "rebind.commit", ["action"] = action })?["conflicts"]);
  public static List<string> Keys(string action) => Strings(Engine.Request(new JsonObject { ["op"] = "rebind.keys", ["action"] = action }));
  public static void ResetKeys(string action) => Engine.Request(new JsonObject { ["op"] = "rebind.reset", ["action"] = action });
  static List<string> Strings(JsonNode? n) {
    var list = new List<string>();
    if (n is JsonArray a) foreach (JsonNode? e in a) list.Add(e?.GetValue<string>() ?? "");
    return list;
  }
}

public static class Subtitle {
  /// <summary>Shows a line on every SubtitleText for `seconds` (at the player's subtitle size).</summary>
  public static void Show(string text, float seconds = 3f) =>
    Engine.Request(new JsonObject { ["op"] = "subtitle.show", ["text"] = text, ["seconds"] = seconds });
  public static void Hide() => Engine.Request(new JsonObject { ["op"] = "subtitle.hide" });
}
