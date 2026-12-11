/* The main entrance of each floor: where the stairs or portal of the normal progression, or level01a's start of a new
 * game, bring the party, moved to the nearest cell with a free view when that arrival faces a closed door. Floors use the
 * game's own index (word 0x69C6A0). */
#ifndef SK_FLOOR_ENTRY_H
#define SK_FLOOR_ENTRY_H

#ifdef __cplusplus
extern "C" {
#endif

#define FE_FLOORS 23

/* Directions as the game keeps them: 0 north, 1 west, 2 south, 3 east. */
typedef struct {
    int x, y, facing;
} fe_entry_t;

/* The game's file name of a floor ("level01a"); NULL outside 0..FE_FLOORS-1. */
const char* fe_file(int floor);
/* The floor's main entrance on the game's original map; 0 when none is proven (level00 has no way in). */
int fe_entry(int floor, fe_entry_t* out);
/* Where the progression's stairs or portal itself leaves the party. */
int fe_arrival(int floor, fe_entry_t* out);

/* A floor's cells as the game keeps them, 21 bytes each in rows of `width`: byte 0 flags (0x10 solid rock), byte 2 walls. */
typedef struct {
    int width, height;
    const unsigned char* cells;
} fe_grid_t;

/* The entrance on a floor whose savegame file holds `grid` (NULL: the original map): the entrance when it still has a
 * free view there, the arrival when only that is still open, 0 when neither is. */
int fe_entry_in(int floor, const fe_grid_t* grid, fe_entry_t* out);
/* Floor indexes in the order the campaign reaches them, level00 left out. */
int fe_progression_count(void);
int fe_progression_at(int position);

#ifdef __cplusplus
}
#endif

#endif
