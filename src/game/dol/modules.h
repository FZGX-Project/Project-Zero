/* modules.h - the game's relocatable modules (fze.<name>.rel), linked into the executable.
 *
 * port: on the console main.rel loads a menu module from the disc into the heap, links it with
 * OSLink/OSLinkFixed and calls the module's _prolog/_epilog through its module header (main_rel
 * relocation.c: rel_load, RelDest). Natively every module is part of the executable; this table gives
 * the module loader the entry points of each module, by the file name the game asks for.
 *
 * Fresh data: a module read from the disc starts with the initial values of its .data and a zeroed .bss on every
 * load. Natively the statics of a module's source files (src/game/<module>/) are placed in the module's own linker
 * sections (module_sections.h, force-included by the build); modules.c keeps a copy of their initial values, taken
 * at program start, and modules_fresh_data puts it back (and zeroes the .bss) right before the loader runs the
 * module's _prolog. Module code therefore needs no hand-written clearing of its statics.
 * Declares GameModule, the data ranges (GameModuleRange, GameModuleData) and modules.c's functions; used by modules.c,
 * main.rel's relocation.c and face.c, the port's diagnostics (src/app/diag_game.c) and tests/game/test_module_data.c.
 * More: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_DOL_MODULES_H
#define FZGX_DOL_MODULES_H

#include "game.h"

typedef struct GameModuleData GameModuleData; /* modules.c: the statics of a module and their initial values */

typedef struct GameModule {
    const char* file_name; /* file name of the module on the disc, e.g. "fze.title.rel" */
    void (*prolog)(void);  /* the module's _prolog, NULL if there is nothing to call */
    void (*epilog)(void);  /* the module's _epilog, NULL if there is nothing to call */
    GameModuleData* data;  /* port: the module's statics, NULL if it has none */
} GameModule;

/* The memory of a module's statics: [data, data_end) the initialised ones (.data), [bss, bss_end) the
 * zero-initialised ones (.bss). Empty (all NULL) for a module without statics or in a build without
 * FZGX_MODULE_SECTIONS. */
typedef struct GameModuleRange {
    u8* data;
    u8* data_end;
    u8* bss;
    u8* bss_end;
} GameModuleRange;

/* The module stored on the disc as `file_name`, NULL if the game has no such module (the console
 * then fails to open the file). */
const GameModule* modules_find(const char* file_name);

/* port: gives the statics of `module` the state of a module just read from the disc: the initial values of its
 * .data and a zeroed .bss. Called by the module loaders right before the module's _prolog. */
void modules_fresh_data(const GameModule* module);

/* port: the memory of the statics of `module` (tests, diagnostics). */
void modules_get_range(const GameModule* module, GameModuleRange* range);

/* port: diagnostics (the session log of src/app): `observer` is called with the module's file name whenever a
 * module is loaded (modules_fresh_data, called by every load); NULL removes it. */
void modules_set_load_observer(void (*observer)(const char* file_name));

#endif
