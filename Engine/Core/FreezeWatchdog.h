#pragma once
// Freeze watchdog (a frozen editor leaves a trace). The editor's main loop calls FreezeBeat() every iteration; a thread
// watches it, and when the loop has not advanced for 5 seconds (and is not in a deliberate wait) it takes the main thread's
// call stack (SuspendThread, a context walk with RtlVirtualUnwind: no heap, no locks, a moment long) and logs it as
// "[warn] freeze: ..." lines: module!symbol+offset (file:line) where a PDB is next to the executable, module+offset
// otherwise. A long freeze is reported again every 15 s, with the stack as it is then. Nothing is uploaded.
// BDG_NO_WATCHDOG=1 turns it off; it is off while a debugger is attached.
#include <string>

namespace bdg {
void StartFreezeWatchdog(double seconds = 5.0); // from the main thread, once
void StopFreezeWatchdog();
void FreezeBeat();                              // each main loop iteration
void FreezeWaiting(bool on);                    // around a wait that is meant to take long (idle sleep, a modal dialog)
int FreezeReports();                            // how many freezes have been logged
std::string LastFreezeReport();                 // the last stack, one frame per line
void FreezeSleepForTest(int ms);                // BDG_FREEZE_TEST: the main thread stands still on purpose
} // namespace bdg
