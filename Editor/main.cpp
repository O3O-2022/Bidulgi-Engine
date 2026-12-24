// Bidulgi Editor entry point. Uses the engine only through the C API (bdg_api.h).
// Usage: BidulgiEditor [--frames N] [--size WxH] [--dump-tokens out.json]
//   --frames N        quit after N frames (smoke test)
//   --size WxH        window size in UI units (design parity test uses the browser's 800x600); BDG_WINDOW_SIZE=WxH is the
//                     same for scripts that start the editor in many places (tools/ci/run.ps1), --size wins
//   --dump-tokens P   write the design token values the engine uses
//   --replay P        execute a command log (JSONL) after start-up
//   --project DIR     open this project (its folder holds Assets/, Scenes/); without it and without a project in the
//                     working folder the editor starts on the project hub
#define _CRT_SECURE_NO_WARNINGS // getenv
#include <bdg/bdg_api.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

int main(int argc, char** argv) {
  bdg_engine_desc desc{};
  desc.title = "Bidulgi Engine - Editor";
  desc.width = 1280;
  desc.height = 720;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996) // getenv: read once at start, before any thread
#endif
  if (const char* env = std::getenv("BDG_WINDOW_SIZE"); env && *env) {
    char* end = nullptr;
    long w = std::strtol(env, &end, 10), h = (end && *end == 'x') ? std::strtol(end + 1, nullptr, 10) : 0;
    if (w > 0 && h > 0) { desc.width = (int32_t)w; desc.height = (int32_t)h; }
  }
#ifdef _MSC_VER
#pragma warning(pop)
#endif
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) desc.max_frames = std::atoi(argv[++i]);
    else if (std::strcmp(argv[i], "--dump-tokens") == 0 && i + 1 < argc) desc.dump_tokens_path = argv[++i];
    else if (std::strcmp(argv[i], "--replay") == 0 && i + 1 < argc) desc.replay_path = argv[++i];
    else if (std::strcmp(argv[i], "--project") == 0 && i + 1 < argc) { // the engine opens the working folder's project
      std::error_code ec;
      const std::filesystem::path dir(argv[++i]); // UTF-8 (utf8.manifest)
      std::filesystem::current_path(dir, ec);
      if (ec) { std::fprintf(stderr, "[error] --project %s: %s\n", argv[i], ec.message().c_str()); return 1; }
    }
    else if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
      char* end = nullptr;
      long w = std::strtol(argv[++i], &end, 10), h = (end && *end == 'x') ? std::strtol(end + 1, nullptr, 10) : 0;
      if (w > 0 && h > 0) { desc.width = (int32_t)w; desc.height = (int32_t)h; }
    }
  }

  bdg_engine* engine = nullptr;
  bdg_result r = bdg_engine_create(&desc, &engine);
  if (r != BDG_OK) { std::fprintf(stderr, "[error] engine create: %s\n", bdg_result_string(r)); return 1; }
  r = bdg_engine_run(engine);
  bdg_engine_destroy(engine);
  return r == BDG_OK ? 0 : 1;
}
