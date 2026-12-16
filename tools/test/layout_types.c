/* The structures of the state log (tools/test/state_log.py layouts): clang dumps their layout once for the console
 * (32-bit big-endian PowerPC) and once for the host, and the comparison pairs the fields by name. Add the header of
 * every type an object of parity_game.c uses. */
#include "game.h"
#include "dolphin/pad.h"
#include "main/_prolog.h"
#include "main/background.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/enemy_ctrl.h"
#include "main/game_c.h"
#include "main/spline.h"

PADStatus parity_t_pad;
PadControlF parity_t_pad_control_f;
GameSettings parity_t_game_settings;
Car parity_t_car;
CarCourse parity_t_course;
CarCpu parity_t_cpu;
Camera parity_t_camera;
GameProgress parity_t_progress; /* the optional object "progress" (state_log.py OPTIONAL_OBJECTS) */
EmberWork parity_t_ember;       /* the optional object "ember" (state_log.py OPTIONAL_OBJECTS) */
BackgroundWork parity_t_bg_work; /* the address of the optional object "ember" (its work block pointer) */
