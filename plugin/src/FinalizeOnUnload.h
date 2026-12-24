// Run this library's static destructors when the MPC unloads it. Include in exactly one .cpp.
//
// zig-built Linux libraries never call __cxa_finalize, so a static object with a destructor leaves the MPC app a
// pointer to code that's gone, and the app crashes when it exits. Found on the MPC XL on 2026-11-26 in the
// Scratchivision Lab project (docs/SDK-ISSUE-cxa-finalize.md there).
#pragma once
#if defined(__linux__)
extern "C" {
extern void* __dso_handle __attribute__((visibility("hidden")));
void __cxa_finalize(void* dso);
}
__attribute__((destructor, used)) static void finalizeThisLibrary() { __cxa_finalize(&__dso_handle); }
#endif
