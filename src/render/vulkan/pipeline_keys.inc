// The Vulkan GX pipeline keys the game uses (vk_pipelines.cpp kGameKeys; docs/RENDERER.md "Pipelines"): renderer
// state numbers (vk_pipelines.h: topology, blend mode and factors, logic op, write masks, shader variant), our own
// data - nothing from the disc. The worker thread makes them at start in this order (after the clear pipelines): the
// earliest display copy at which a recorded run first needed each key.
// Made by tools/render/pipeline_keys.py on 2026-11-03 at commit bf73ff9 from 89 program runs: the 16 game scenarios of
// tools/render/vk_guard.py (boot, menus, time attack, Grand Prix, VS 2 and 4 players, story, movies, wide screen,
// ultrawide, the in-game menu, unlocked frame rate) and the game runs of the 104 ctests that `ctest -E "^render_|_gl"`
// selects (the tests without the game write nothing), each with FZGX_PIPELINE_KEYS_OUT.
// Record it again after a change of the key (kPipelineKeyLayout) or of
// what the game draws: python -I tools/render/pipeline_keys.py record <build dir> (render_pipelines_prebuilt
// fails when a key the game uses is missing; players' computers add such keys to their learned list).
static_assert(kPipelineKeyLayout == 1, "pipeline_keys.inc was recorded with another key layout: record it again");
constexpr uint32_t kGameKeys[] = {
    0x0c000, 0x0c2c4, 0x0c014, 0x0c0c4, 0x0c374, 0x1c0c4, 0x1c2c4, 0x0c094,
    0x0c095, 0x1c094, 0x0c2c5, 0x0c044, 0x1c0a4, 0x0c084, 0x1c144, 0x04094,
    0x0e808,
};
