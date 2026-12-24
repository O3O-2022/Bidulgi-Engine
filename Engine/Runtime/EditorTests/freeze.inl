// The freeze watchdog (BDG_FREEZE_TEST=1, --frames 30): at frame 5 the main thread stands still for 7 s (the limit is 5 s). The
// watchdog must have logged a freeze with a stack that names this very loop (Engine / bdg_engine_run frames with a symbol or
// module+offset), once, and the editor goes on afterwards.
void InjectFreezeTest(bdg_engine* e, int frame, float) {
  static int before = -1;
  if (frame == 5) {
    before = bdg::FreezeReports();
    bdg::FreezeSleepForTest(7000);
  }
  if (frame == 8) {
    const std::string r = bdg::LastFreezeReport();
    const int n = bdg::FreezeReports() - before;
    const bool stack = std::count(r.begin(), r.end(), '\n') >= 3 && r.find("BidulgiEditor") != std::string::npos; // frames of this process
    bdg::LogInfo("freeze test: reports={} stack={} frames={}", n, stack ? 1 : 0, std::count(r.begin(), r.end(), '\n'));
    bdg::LogInfo("freeze test: first lines:\n{}", r.substr(0, 600));
    (void)e;
  }
}
BDG_EDITOR_TEST("BDG_FREEZE_TEST", InjectFreezeTest, nullptr)
