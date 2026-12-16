/* Hands the long texts to the game (disc_texts.h): the game's buffers by window number (text_windows.h order). The
 * biographies' buffer is the game's text record (ProfileTextData); the bytes are copied into it, so the game reads
 * them through the record's own type. */
#include "disc_texts.h"

#include <string.h>

#include "dol/disc_texts.h"
#include "profile/profile.h"

static void* disc_texts_game_buffer(int which) {
    switch (which) {
        case 0:
            return &g_disc_texts_profile;
        case 1:
            return g_disc_texts_story;
        case 2:
            return g_disc_texts_interview;
        default:
            return NULL;
    }
}

unsigned long disc_texts_game_size(int which) {
    switch (which) {
        case 0:
            return (unsigned long)sizeof(g_disc_texts_profile);
        case 1:
            return (unsigned long)sizeof(g_disc_texts_story);
        case 2:
            return (unsigned long)sizeof(g_disc_texts_interview);
        default:
            return 0;
    }
}

void disc_texts_game_copy(int which, const void* bytes, unsigned long size) {
    void* buffer = disc_texts_game_buffer(which);
    if (buffer != NULL && size == disc_texts_game_size(which)) memcpy(buffer, bytes, size);
}
