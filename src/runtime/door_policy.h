/* Unlock All Doors without the guest: which cell codes guard a door with nothing but their lock word, and the verdict on
 * one refusal of the door routine 0x41CE8B. The routine asks the callback of the party's cell (phase 0x0F) and opens on a
 * non-zero answer; for the codes listed the answer is "lock word +9 is not -1", what a matching key leaves. */
#ifndef SK_DOOR_POLICY_H
#define SK_DOOR_POLICY_H

#ifdef __cplusplus
extern "C" {
#endif

/* 1 when the code's callback refuses a door only while the cell's lock word is -1 (tools/unicorn/sk_doors.py). */
int door_lock_code(int code);
int door_lock_code_count(void);
int door_lock_code_at(int index);

typedef enum {
    DOOR_ORIGINAL,           /* the game's own answer stands: the cheat is off or the door opens anyway */
    DOOR_UNLOCKED,           /* the refusal was the lock word alone: the door opens as with its key */
    DOOR_PROTECTED_SCRIPT,   /* the cell's script refuses for another reason: a story or scripted door */
    DOOR_PROTECTED_STATE,    /* a lock-word code refused with its word not -1 */
    DOOR_PROTECTED_CONTEXT,  /* not the party's own closed door, or not its cell's callback */
    DOOR_VERDICT_COUNT
} door_verdict_t;

typedef struct {
    int enabled;
    int answer;            /* the callback's AX */
    int code;              /* the party cell's +7 */
    int lock_word;         /* the party cell's +9 */
    int closed_door_ahead; /* the party cell's side it faces is a door and shut */
    int own_callback;      /* the callback asked is the table entry of `code` */
} door_ask_t;

door_verdict_t door_decide(const door_ask_t* ask);
const char* door_verdict_text(door_verdict_t v);

/* The setting, read from any thread. */
void door_unlock_set(int on);
int door_unlock_enabled(void);

typedef struct {
    unsigned asked;     /* refusals seen while the cheat was on */
    unsigned unlocked;
    unsigned protected_[DOOR_VERDICT_COUNT];
} door_stats_t;

void door_count(door_verdict_t v);
door_stats_t door_stats(void);

#ifdef __cplusplus
}
#endif

#endif
