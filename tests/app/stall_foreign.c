/* A module of "another program" for the stall catcher's unit test (tests/app/test_stall.cpp, docs/DIAGNOSTICS.md
 * "Stalls"): built into a folder of its own (not the test program's folder), so that the privacy setting's rule
 * (src/app/stall.h our_module_path) treats it as another program's module, as an overlay's hook loaded into the game
 * would be. It calls back into the test program, so that it is on the calling thread's stack while the callback
 * sleeps. */
__declspec(dllexport) int stall_foreign_call(void (*fn)(void));

int stall_foreign_call(void (*fn)(void)) {
    volatile int after = 1;
    fn();
    return after + 1; /* (work after the call: not a tail call, so this frame stays on the stack) */
}
