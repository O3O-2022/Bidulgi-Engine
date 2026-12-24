// Web player, step (a): an SDL3 window with a WebGL2 context that clears the screen every frame (the engine loop comes in later steps).
#include <SDL3/SDL.h>
#include <GLES3/gl3.h>
#include <emscripten.h>
#include <cmath>
#include <cstdio>

static SDL_Window* gWindow = nullptr;
static int gFrame = 0;

static void Frame() {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {}
  int w = 0, h = 0;
  SDL_GetWindowSizeInPixels(gWindow, &w, &h);
  glViewport(0, 0, w, h);
  const float t = (float)gFrame++ * 0.01f;
  glClearColor(0.16f, 0.18f + 0.04f * std::sin(t), 0.21f, 1.f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  SDL_GL_SwapWindow(gWindow);
}

int main() {
  if (!SDL_Init(SDL_INIT_VIDEO)) { std::printf("SDL_Init failed: %s\n", SDL_GetError()); return 1; }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  gWindow = SDL_CreateWindow("Bidulgi", 960, 540, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  if (!gWindow) { std::printf("window failed: %s\n", SDL_GetError()); return 1; }
  SDL_GLContext ctx = SDL_GL_CreateContext(gWindow);
  if (!ctx) { std::printf("GL context failed: %s\n", SDL_GetError()); return 1; }
  std::printf("bdg-web: %s | %s\n", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));
  emscripten_set_main_loop(Frame, 0, 1);
  return 0;
}
