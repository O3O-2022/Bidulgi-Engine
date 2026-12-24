// The game C++ module the unit tests load (4-6): built several times with BDG_TEST_VERSION
// 1, 2 = normal builds; 3 = its State grew (state starts fresh); 4 = crashes in Update; 5 = no BDG_MODULE.
#include <bdg/game.h>
#ifndef BDG_TEST_VERSION
#define BDG_TEST_VERSION 1
#endif

struct ProbeState {
  int ticks = 0, plays = 0, loads = 0;
#if BDG_TEST_VERSION == 3
  int extra = 0;
#endif
};

struct Probe : bdg::Module<ProbeState> {
  void OnLoad() override { ++state.loads; }
  void OnPlay() override { ++state.plays; }
  void Update(double) override {
#if BDG_TEST_VERSION == 4
    volatile int* p = nullptr;
    *p = 1;
#endif
    ++state.ticks;
    const std::string id = bdg::Find("probe");
    bdg::Set(id, "Transform.position.x", BDG_TEST_VERSION * 10);
    bdg::Set(id, "Transform.position.y", state.ticks);
    bdg::Set(id, "Transform.position.z", state.plays * 100 + state.loads);
  }
};

#if BDG_TEST_VERSION != 5
BDG_MODULE(Probe)
#else
extern "C" BDG_MODULE_EXPORT int bdg_module_abi(void) { return BDG_MODULE_ABI; } // the other exports are missing
#endif
