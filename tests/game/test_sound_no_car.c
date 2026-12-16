/* The race sound updates with a sound slot that holds "no machine" (SoundPlayer.car = 0xFF; src/game/main/sound.c
 * sound_race_update, sound_race_landing_update, sound_race_input_update). The original indexes its per-machine counter
 * tables (s8[30][2]) with 255 there: entry 255 is 0x1FE bytes past each table's start, on other objects of main.rel's
 * .bss, and the console counts those bytes up. Checks that the port's counters of "no machine" land on the same bytes
 * (s_sound_slider and s_camera_car_dist, as the console holds them), that the slot's machine reads as flags 0 and
 * speed 0, and that nothing else changes. No game data needed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "main/camera.h"
#include "main/game_c.h"
#include "main/sound.h"

static int s_failures = 0;

#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      s_failures++;                                          \
    }                                                        \
  } while (0)

/* the console's addresses (main_rel .bss) of the bytes the counters of machine 255 use: hit counters 0x6F24C + 0x1FE,
 * scrape counters 0x6F288 + 0x1FE (both in s_sound_slider at 0x6F41C), landing counters 0x6F368 + 0x1FE (bytes 2 and 3
 * of s_camera_car_dist[16], 0x6F524 + 0x40) */
#define HIT_HITS 0x2E
#define HIT_SINCE 0x2F
#define SCRAPE_HITS 0x6A
#define SCRAPE_SINCE 0x6B
#define LANDING_HITS 0x6F566
#define LANDING_SINCE 0x6F567

static u8 dist_byte(u32 orig) {
  u8* byte = camera_car_dist_orig_byte(orig);

  CHECK(byte != NULL);
  return byte != NULL ? *byte : 0xEE;
}

int main(void) {
  u8 slider_before[0x104];
  s32 i;
  s32 frame;

  /* bytes the counters leave alone keep their values */
  for (i = 0; i < (s32)sizeof(slider_before); i++) {
    slider_before[i] = (u8)(0x40 + i);
    sound_slider_set(slider_before[i], (s16)i);
  }
  sound_slider_set(0, HIT_HITS);
  sound_slider_set(0, HIT_SINCE);
  sound_slider_set(0, SCRAPE_HITS);
  sound_slider_set(0, SCRAPE_SINCE);
  slider_before[HIT_HITS] = slider_before[HIT_SINCE] = slider_before[SCRAPE_HITS] = slider_before[SCRAPE_SINCE] = 0;

  /* the accessor's byte order: the console's big-endian float bytes */
  CHECK(camera_car_dist_orig_byte(0x6F523) == NULL);
  CHECK(camera_car_dist_orig_byte(0x6F524 + 30 * 4) == NULL);
  CHECK(camera_car_dist_orig_byte(0x6F524) != NULL);
  *camera_car_dist_orig_byte(0x6F564) = 0x41; /* the float's upper bytes 0x41 0x00 (8.0f) */
  *camera_car_dist_orig_byte(0x6F565) = 0x00;
  *camera_car_dist_orig_byte(LANDING_HITS) = 0;
  *camera_car_dist_orig_byte(LANDING_SINCE) = 0;

  /* a replay frame (game_is_own_scene_or_replay), one player, its sound slot without a machine */
  g_game_mode = MD_REPLAY;
  g_game_settings.players = 1;
  g_sound_player_count = 1;
  memset(g_sound_players, 0, sizeof(g_sound_players));
  g_sound_players[0].car = 0xFF;

  for (frame = 1; frame <= 70; frame++) {
    sound_race_update();
    /* flags 0: the hit (no 0x00800000), scrape (no 0x02000000) and landing (no CAR_FLAG_LANDED) counters count up */
    CHECK(sound_slider_get(HIT_SINCE) == (frame < 10 ? frame : 10));
    CHECK(sound_slider_get(HIT_HITS) == 0);
    CHECK(sound_slider_get(SCRAPE_SINCE) == (frame < 30 ? frame : 30));
    CHECK(sound_slider_get(SCRAPE_HITS) == 0);
    CHECK(dist_byte(LANDING_SINCE) == (frame < 60 ? frame : 60));
    CHECK(dist_byte(LANDING_HITS) == 0);
    if (s_failures != 0) {
      printf("frame %d\n", (int)frame);
      break;
    }
  }
  /* the float's upper bytes and the other slider bytes are untouched */
  CHECK(dist_byte(0x6F564) == 0x41);
  CHECK(dist_byte(0x6F565) == 0x00);
  for (i = 0; i < (s32)sizeof(slider_before); i++) {
    if (i == HIT_SINCE || i == SCRAPE_SINCE) {
      continue;
    }
    CHECK(sound_slider_get((s16)i) == slider_before[i]);
  }

  /* a pending flag-0x10 hit of the byte the console reads is reset at the clamp */
  *camera_car_dist_orig_byte(LANDING_HITS) = 3;
  *camera_car_dist_orig_byte(LANDING_SINCE) = 60;
  sound_race_landing_update();
  CHECK(dist_byte(LANDING_HITS) == 0);
  CHECK(dist_byte(LANDING_SINCE) == 60);

  if (s_failures != 0) {
    printf("%d failure(s)\n", s_failures);
    return 1;
  }
  printf("ok\n");
  return 0;
}
