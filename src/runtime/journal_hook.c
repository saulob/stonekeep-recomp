#include "dos32.h"
#include "journal_state.h"
#include "recomp_types.h"

void sk_journal_screen(void (*lifted)(void));

/* tools/run_lift.py overrides 0x40601E, the journal's screen, whose first argument is the page (0 to 5). */
void sk_journal_screen(void (*lifted)(void)) {
    sk_journal_enter((int)(g_eax & 0xFFFFu));
    lifted();
    sk_journal_leave();
}
