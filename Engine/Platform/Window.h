#pragma once
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Window;

namespace bdg {
enum class Key {
  None, Tab, Enter, Space, Escape, Backspace, Delete, Left, Right, Up, Down, Home, End, PageUp, PageDown, Insert,
  F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
  Minus, Equals, Slash // also the keypad's - and + (UI zoom: Ctrl+- / Ctrl+=)
};
const char* KeyName(Key k);            // "A", "F5", "Delete", "0"
Key KeyFromName(std::string_view name); // inverse of KeyName (case-insensitive); Key::None if unknown

// Platform-neutral input event. Coordinates are in drawable pixels (same space as rendering).
struct InputEvent {
  enum class Type { MouseMove, MouseDown, MouseUp, KeyDown, Text, TextEditing, Wheel, KeyUp, DropFile } type = Type::MouseMove;
  // DropFile: text = the dropped file or folder (UTF-8 path), x / y = where it was dropped
  float x = 0, y = 0;
  int button = 0;     // 1 = left
  Key key = Key::None;
  bool shift = false, ctrl = false, alt = false;
  std::string text;   // Text: committed UTF-8 text. TextEditing: IME composition in progress ("" = cleared)
  float wheel = 0;     // Wheel: notches, positive = away from the user (scroll up)
};

// Platform layer: window, GL context, events. Upper layers never see SDL.
class Window {
public:
  // hidden: never shown (automated runs); the caller draws into an offscreen frame (RHI::SetOffscreenFrame).
  bool Create(const char* title, int32_t w, int32_t h, bool hidden = false);
  bool Hidden() const { return hidden_; }
  void Destroy();
  // false = quit requested. waitMs > 0: sleep in the OS until an event arrives or the timeout passes
  // (idle editor uses ~0% CPU/GPU instead of redrawing thousands of times per second).
  bool PumpEvents(int32_t waitMs = 0);
  bool HadEvents() const { return hadEvents_; } // anything arrived in the last PumpEvents (input, resize, expose, Wake)
  void Wake();                                  // thread-safe: makes a sleeping PumpEvents return now
  void Present();
  enum class Cursor { Default, ResizeH, ResizeV };
  void SetCursor(Cursor c);
  void SetMouseCapture(bool on); // keep receiving mouse events outside the window while dragging
  // Game player (queue 7-4): window title; mode 0 windowed, 1 borderless (desktop size), 2 exclusive fullscreen.
  void SetTitle(const std::string& title);
  void SetGameMode(int mode, bool resizable, bool showCursor);
  void SetWindowSize(int32_t w, int32_t h); // windowed size (settings menu); a fullscreen window keeps its mode
  bool HasFocus() const; // keyboard focus (the game mutes in the background unless audio.playInBackground)
  // First-person look in a built game: the cursor is hidden and held; mouse moves still arrive, with a position that
  // keeps adding the relative motion (so code that takes deltas between positions works the same).
  void SetRelativeMouse(bool on);
  // Swap interval actually in effect: -1 adaptive vsync, 1 vsync, 0 off. Request -1 to try adaptive, then 1.
  int SwapInterval() const { return swapInterval_; }
  void SetSwapInterval(int interval);
  float RefreshRate() const;             // Hz of the window's display (60 if unknown)
  static void SleepPrecise(double ms);   // frame limiter
  void GetDrawableSize(int32_t& w, int32_t& h) const;
  float GetDisplayScale() const; // OS UI scale for this window's monitor (1.0 = 100%, 1.5 = 150%)
  static void* GetGLProcAddress(const char* name); // for the GL loader

  const std::vector<InputEvent>& Events() const { return events_; } // events of the last PumpEvents
  void InjectEvent(const InputEvent& e) { events_.push_back(e); }    // tests / automation

  // IME: where the composition / candidate window should appear (drawable pixels).
  void SetTextInputArea(float x, float y, float w, float h, int cursorOffsetPx);
  std::string GetClipboardText() const;
  bool OpenURL(const std::string& url); // default browser / file explorer (file:///)
  // The system's file picker (several files): the chosen files arrive as DropFile events on a later PumpEvents, as
  // if dropped from Explorer (x = y = -1). Not shown in hidden (automated) windows.
  void OpenFileDialog();
  // The system's folder picker: `done` runs on a later PumpEvents (the main thread) with the chosen folder; not at
  // all when cancelled. Hidden (automated) windows answer with BDG_DIALOG_ANSWER when it is set, else nothing.
  void OpenFolderDialog(std::function<void(const std::string&)> done);
  void* NativeHandle() const;           // HWND on Windows (accessibility bridge)
  void SetClipboardText(const std::string& text);

private:
  bool hidden_ = false;
  std::string clipboard_; // hidden (automated) runs: a private clipboard
  std::vector<InputEvent> events_;
  SDL_Window* window_ = nullptr;
  void* glContext_ = nullptr;
  uint32_t wakeEvent_ = 0;
  int swapInterval_ = 0;
  bool hadEvents_ = false;
  bool relative_ = false;
  float relMouse_[2] = {0, 0}; // the relative mouse's made-up position
  std::mutex dialogMutex_;     // the file picker answers on another thread
  std::vector<std::string> dialogFiles_;
  static void DialogDone(void* self, const char* const* files, int filter);
  std::function<void(const std::string&)> folderDone_; // the open folder picker's answer (main thread)
  std::string folderAnswer_;                            // set by FolderDone (dialogMutex_)
  bool folderAnswered_ = false;
  static void FolderDone(void* self, const char* const* files, int filter);
};
}
