# 0.11.0: the fixes of the reads and writes past the end of objects that the checking build reports in the sound code
# (a car index of 255 or -1 reaching the per-car sound tables and the car flags; docs/OUT_OF_BOUNDS.md). Each fix gives
# the original's result at that read or write and has a test that fails without it. Included by tests/CMakeLists.txt
# after v0110_sanitize.cmake; quick tests are appended to fzgx_quick_tests here.
#
# The tests are added here together with the fixes.
