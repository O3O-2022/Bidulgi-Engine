// OnGUI from C# (GUI-5, Docs/features/on-gui.md): immediate controls for debugging.
//
//   void OnGUI() {
//     GUI.Window("enemy", "Enemy", 10, 10, () => {
//       GUI.Label($"hp {hp}");
//       if (GUI.Button("Heal")) hp = 100;
//       speed = GUI.Slider("speed", speed, 0, 10);
//     }, debug: true);                    // debug windows are left out of a Shipping build
//   }
//
// The calls are collected and go to the engine in one request per behaviour and frame; a click or a change comes
// back on the next frame. Two controls with the same label are told apart by their order, or by key:.
using System;
using System.Collections.Generic;
using System.IO;
using System.Numerics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Bidulgi;

public static class GUI {
  public readonly record struct Rect(float X, float Y, float Width, float Height);

  static MemoryStream? s_bytes;
  static Utf8JsonWriter? s_json;
  static readonly Dictionary<string, int> s_seen = new();
  static JsonObject? s_news;
  static string s_path = "", s_owner = "";
  static bool s_debug = true;
  static int s_count;

  internal static void Begin(string owner) {
    var state = Engine.Request(new JsonObject { ["op"] = "gui.take", ["owner"] = owner }) as JsonObject;
    s_owner = owner;
    s_news = state?["r"] as JsonObject;
    s_debug = state?["debug"]?.GetValue<bool>() ?? true;
    s_seen.Clear();
    s_path = "";
    s_count = 0;
    s_bytes = new MemoryStream();
    s_json = new Utf8JsonWriter(s_bytes);
    s_json.WriteStartArray();
  }

  internal static void End() {
    if (s_json == null) return;
    s_json.WriteEndArray();
    s_json.Flush();
    s_json = null;
    if (s_count > 0)
      Engine.Request(new JsonObject { ["op"] = "gui.submit", ["owner"] = s_owner, ["cmds"] = JsonNode.Parse(s_bytes!.ToArray()) });
  }

  // one call: [kind, id, text, value, a, b, items, rect]
  static string Add(string kind, string label, string? key, JsonNode? value = null, float a = 0, float b = 0, string[]? items = null, Rect? at = null) {
    if (s_json == null) throw new EngineException($"GUI.{kind}: only inside OnGUI");
    string id = s_path + "/" + (key ?? kind + ":" + label);
    int n = s_seen.TryGetValue(id, out int had) ? had + 1 : 1;
    s_seen[id] = n;
    if (n > 1) id += "#" + n;
    Utf8JsonWriter j = s_json;
    j.WriteStartArray();
    j.WriteStringValue(kind);
    j.WriteStringValue(id);
    j.WriteStringValue(label);
    if (value == null) j.WriteNumberValue(0); else value.WriteTo(j);
    j.WriteNumberValue(a);
    j.WriteNumberValue(b);
    j.WriteStartArray();
    if (items != null) foreach (string item in items) j.WriteStringValue(item);
    j.WriteEndArray();
    j.WriteStartArray();
    if (at is Rect r) { j.WriteNumberValue(r.X); j.WriteNumberValue(r.Y); j.WriteNumberValue(r.Width); j.WriteNumberValue(r.Height); }
    j.WriteEndArray();
    j.WriteEndArray();
    ++s_count;
    return id;
  }
  static void Close() {
    s_json!.WriteStartArray();
    s_json.WriteStringValue("end");
    s_json.WriteEndArray();
  }
  static void Group(string kind, string? key, Action body, float a = 0) {
    string id = Add(kind, "", key, null, a);
    string outer = s_path;
    s_path = id;
    try { body(); } finally { s_path = outer; Close(); }
  }
  static JsonNode? News(string id) => s_news != null && s_news.TryGetPropertyValue(id, out JsonNode? v) ? v : null;

  /// <summary>A window that can be dragged by its title and collapsed; x, y: where it first appears.</summary>
  public static void Window(string key, string title, float x, float y, Action body, float width = 260, float height = 0, bool debug = false) {
    if (debug && !s_debug) return;
    string id = Add("win", title, key, JsonValue.Create(debug ? 1 : 0), x, y, null, new Rect(0, 0, width, height));
    string outer = s_path;
    s_path = id;
    try { body(); } finally { s_path = outer; Close(); }
  }
  public static void Horizontal(Action body) => Group("h", null, body);
  public static void Vertical(Action body) => Group("v", null, body);
  public static void Scroll(string key, float height, Action body) => Group("scroll", key, body, height);
  public static void Space(float pixels = 8) => Add("space", "", null, null, pixels);

  public static void Label(string text, Rect? at = null) => Add("label", text, "label", at: at);
  public static bool Button(string label, string? key = null, Rect? at = null) => News(Add("button", label, key, at: at)) != null;
  /// <summary>True on every frame the button is held.</summary>
  public static bool RepeatButton(string label, string? key = null, Rect? at = null) => News(Add("repeat", label, key, at: at)) != null;
  public static bool Toggle(string label, bool value, string? key = null, Rect? at = null) =>
    News(Add("toggle", label, key, JsonValue.Create(value ? 1 : 0), at: at))?.GetValue<bool>() ?? value;
  public static float Slider(string label, float value, float min, float max, string? key = null, Rect? at = null) =>
    News(Add("slider", label, key, JsonValue.Create(value), min, max, at: at))?.GetValue<float>() ?? value;
  public static string TextField(string key, string text, Rect? at = null) => News(Add("field", text, key, at: at))?.GetValue<string>() ?? text;
  public static string TextArea(string key, string text, int lines = 3, Rect? at = null) =>
    News(Add("area", text, key, null, lines, at: at))?.GetValue<string>() ?? text;
  /// <summary>The chosen index, from 0.</summary>
  public static int Toolbar(string key, int selected, string[] items, Rect? at = null) =>
    News(Add("toolbar", "", key, JsonValue.Create(selected), items: items, at: at))?.GetValue<int>() ?? selected;
  public static int SelectionGrid(string key, int selected, string[] items, int columns, Rect? at = null) =>
    News(Add("grid", "", key, JsonValue.Create(selected), columns, items: items, at: at))?.GetValue<int>() ?? selected;
  public static void ProgressBar(float fraction, string label = "", Rect? at = null) => Add("progress", label, "progress", JsonValue.Create(fraction), at: at);
  public static void Image(string asset, float width, float height, Rect? at = null) => Add("image", asset, null, null, width, height, at: at);
}
