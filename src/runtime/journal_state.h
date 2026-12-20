/* The journal (Tab, or 1 to 6): a full-screen screen of SK.EXE's own, run by 0x40601E between the fades the dispatcher at
 * 0x421A61 draws around it. It is not one of the 0x45D0DE menus, so nothing else says the dungeon is not on screen. The game
 * thread marks it (journal_hook.c); the presenter reads it. */
#ifndef SK_JOURNAL_STATE_H
#define SK_JOURNAL_STATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The pages of the journal, as the keys 1 to 6 (and Tab, which is the last) select them. */
#define SK_JOURNAL_PAGES 6

/* Nested entries count; the screen is up while any is open. `visit` counts openings since the start. */
void sk_journal_enter(int page);
void sk_journal_leave(void);
void sk_journal_reset(void);

/* 1 while the screen is up; `visit` (may be NULL) is its opening number, `page` (may be NULL) the page it opened on. */
int sk_journal_screen_active(uint32_t* visit, int* page);

/* The game thread presented a picture (the flip routines); counted only while the screen is up. */
void sk_journal_note_flip(void);
/* The pictures the game presented since the screen opened. */
uint32_t sk_journal_flips(void);

/* One line per change of state, from the thread that changed it; NULL turns it off. */
void sk_journal_set_log(void (*log)(const char* line));

#ifdef __cplusplus
}
#endif

#endif
