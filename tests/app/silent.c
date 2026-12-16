/* Test helper (ctest scenario_output_sentinel_selftest, tests/cmake/v090_window.cmake): a program that ignores its
   arguments, prints nothing and ends with exit code 0 - what tests/scenarios/run_scenario.cmake would see of a program
   whose output never reached the test. The runner must fail on it instead of passing every "# expect-not:" line. */
int main(void) { return 0; }
