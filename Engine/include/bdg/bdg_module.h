/* Bidulgi Engine game module ABI (4-6 fast C++ iteration).
 *
 * A game C++ module is a DLL the editor builds from <project>/Native/<Module>/*.cpp and swaps in while it runs.
 * It sees only this C ABI (and the thin C++ wrapper bdg/game.h on top of it): no engine headers, no engine
 * library to link, so building a module never rebuilds the engine.
 *
 * The engine calls the exports below; everything else goes through bdg_host::request, the same JSON request
 * API that C# and Lua use (ops "find", "get", "set", "log", "events.emit" ...; see Docs/architecture/scripting.md).
 */
#ifndef BDG_MODULE_H
#define BDG_MODULE_H
#include <stddef.h>

#define BDG_MODULE_ABI 1

#ifdef _WIN32
#define BDG_MODULE_EXPORT __declspec(dllexport)
#else
#define BDG_MODULE_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bdg_host {
  int abi;   /* BDG_MODULE_ABI of the engine */
  void* ctx; /* pass back to the functions below */
  /* A JSON request ({"op":"get","target":"g1","path":"Transform.position.x"}) answered with
     {"ok":true,"value":...} or {"ok":false,"error":"..."}. The answer stays valid until the next request. */
  const char* (*request)(void* ctx, const char* json);
  /* level: 0 info, 1 warning, 2 error */
  void (*log)(void* ctx, int level, const char* text);
} bdg_host;

/* Exports of a module (bdg/game.h's BDG_MODULE writes them):
 *   int    bdg_module_abi(void);                                     BDG_MODULE_ABI it was built with
 *   int    bdg_module_load(const bdg_host*, const void* state, size_t size);  state of the module it replaces
 *                                                                    (NULL, 0 on a first load); 0 = refuse
 *   void   bdg_module_play(int playing);                             play mode started (1) or stopped (0)
 *   void   bdg_module_update(double dt);                             each play-mode frame, game time
 *   size_t bdg_module_save(void* buffer, size_t capacity);           its state for the next version; returns
 *                                                                    the size (call again when it is bigger)
 *   void   bdg_module_unload(void);                                  before the DLL is freed
 */
typedef int (*bdg_module_abi_fn)(void);
typedef int (*bdg_module_load_fn)(const bdg_host* host, const void* state, size_t size);
typedef void (*bdg_module_play_fn)(int playing);
typedef void (*bdg_module_update_fn)(double dt);
typedef size_t (*bdg_module_save_fn)(void* buffer, size_t capacity);
typedef void (*bdg_module_unload_fn)(void);

#ifdef __cplusplus
}
#endif
#endif
