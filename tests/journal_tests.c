/* The journal's state and what the HUD does while it is up (SK-22U4S5): the production state module and policy, no window. */
#include <stdio.h>
#include <string.h>

#include "compass_policy.h"
#include "guest_format.h"
#include "journal_state.h"

static int g_failed;
static char g_lines[16][200];
static int g_line_count;

#define CHECK(condition, message)                                       \
    do {                                                                \
        if (!(condition)) {                                             \
            ++g_failed;                                                 \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, message); \
        }                                                               \
    } while (0)

static void record(const char* line) {
    if (g_line_count < 16) snprintf(g_lines[g_line_count], sizeof g_lines[0], "%s", line);
    ++g_line_count;
}

static void fresh(void) {
    sk_journal_reset();
    g_line_count = 0;
    sk_journal_set_log(record);
}

static void test_opens_and_closes(void) {
    uint32_t visit = 99;
    int page = 99;
    fresh();
    CHECK(!sk_journal_screen_active(&visit, &page), "the journal starts closed");
    CHECK(visit == 0, "no opening yet");
    sk_journal_enter(5);
    CHECK(sk_journal_screen_active(&visit, &page), "up after enter");
    CHECK(visit == 1 && page == 5, "first opening, Tab's page");
    sk_journal_leave();
    CHECK(!sk_journal_screen_active(&visit, &page), "closed after leave");
    CHECK(visit == 1, "the count stays");
    CHECK(g_line_count == 2, "one line for the opening, one for the closing");
    CHECK(strstr(g_lines[0], "opened") && strstr(g_lines[0], "page 5") && strstr(g_lines[0], "opening 1"), "the opening line");
    CHECK(strstr(g_lines[1], "closed") && strstr(g_lines[1], "opening 1"), "the closing line");
}

static void test_state_changes_only(void) {
    fresh();
    sk_journal_enter(0);
    sk_journal_enter(0);
    CHECK(g_line_count == 1, "a nested entry is not a change");
    sk_journal_leave();
    CHECK(sk_journal_screen_active(NULL, NULL), "still up inside the outer entry");
    CHECK(g_line_count == 1, "leaving the inner entry is not a change");
    sk_journal_leave();
    CHECK(!sk_journal_screen_active(NULL, NULL), "closed with the outer");
    CHECK(g_line_count == 2, "one closing line");
    sk_journal_leave();
    CHECK(!sk_journal_screen_active(NULL, NULL), "a stray leave does not open it");
    CHECK(g_line_count == 2, "a stray leave says nothing");
    sk_journal_enter(1);
    CHECK(sk_journal_screen_active(NULL, NULL), "a stray leave left no debt: the next opening works");
}

static void test_consecutive_openings(void) {
    uint32_t visit = 0;
    fresh();
    for (int i = 1; i <= 50; ++i) {
        sk_journal_enter(i % SK_JOURNAL_PAGES);
        CHECK(sk_journal_screen_active(&visit, NULL) && visit == (uint32_t)i, "each opening is counted");
        sk_journal_leave();
        CHECK(!sk_journal_screen_active(NULL, NULL), "each one closes");
    }
    CHECK(g_line_count == 100, "two lines per opening, none repeated");
}

static void test_page_is_kept_in_range(void) {
    int page = -1;
    fresh();
    sk_journal_enter(77);
    CHECK(sk_journal_screen_active(NULL, &page) && page == 0, "a page the game never passes is the first");
    sk_journal_leave();
    sk_journal_enter(-3);
    CHECK(sk_journal_screen_active(NULL, &page) && page == 0, "so is a negative one");
    sk_journal_leave();
}

static void test_flips_are_counted_while_it_is_up(void) {
    fresh();
    sk_journal_note_flip();
    CHECK(sk_journal_flips() == 0, "a picture of the dungeon is not the journal's");
    sk_journal_enter(0);
    sk_journal_note_flip();
    sk_journal_note_flip();
    CHECK(sk_journal_flips() == 2, "the pictures of the open screen");
    sk_journal_leave();
    sk_journal_note_flip();
    CHECK(sk_journal_flips() == 2, "the count stays until the next opening");
    sk_journal_enter(0);
    CHECK(sk_journal_flips() == 0, "and starts again with it");
    sk_journal_leave();
}

static void test_log_is_optional(void) {
    sk_journal_reset();
    sk_journal_set_log(NULL);
    sk_journal_enter(2);
    sk_journal_leave();
    CHECK(!sk_journal_screen_active(NULL, NULL), "works without a log");
}

static void test_hud_is_hidden_over_the_journal(void) {
    cp_scene_t play = {1, 0, 0, 0, 1, 0};
    cp_scene_t journal = play;
    cp_scene_t menu = play;
    cp_configure(1, 1, 0);
    CHECK(cp_hud_allowed(&play) && cp_compass_allowed(&play) && cp_minimap_allowed(&play), "the dungeon shows the HUD");
    journal.modal_screen = 1;
    CHECK(!cp_hud_allowed(&journal), "no HUD over the journal");
    CHECK(!cp_compass_allowed(&journal), "no compass over the journal");
    CHECK(!cp_minimap_allowed(&journal), "no minimap over the journal");
    menu.game_menu = 1;
    CHECK(!cp_minimap_allowed(&menu), "the game's menus still hide it");
    journal.modal_screen = 0;
    CHECK(cp_minimap_allowed(&journal), "back on the dungeon the minimap is back at once");
    cp_configure(0, 0, 0);
}

static uint8_t g_memory[0x1000];

static uint8_t memory_byte(uint32_t va) { return va < sizeof g_memory ? g_memory[va] : 0; }

static void poke_text(uint32_t va, const char* text) { memcpy(&g_memory[va], text, strlen(text) + 1); }

static void poke_cell(uint32_t va, uint32_t value) { memcpy(&g_memory[va], &value, sizeof value); }

static void test_message_text(void) {
    char out[200];
    memset(g_memory, 0, sizeof g_memory);
    poke_text(0x100, "FOPEN failure %s not GROUPED");
    poke_text(0x200, "bookfont.mmp");
    poke_cell(0x300, 0x200);
    CHECK(sk_guest_format(out, sizeof out, 0x100, 0x300, memory_byte) == (int)strlen("FOPEN failure bookfont.mmp not GROUPED"),
          "the length of the message");
    CHECK(!strcmp(out, "FOPEN failure bookfont.mmp not GROUPED"), "a string argument");
    poke_text(0x100, "OUT OF MEMORY allocating: %s (%d bytes) %x %c %%");
    poke_text(0x200, "map");
    poke_cell(0x300, 0x200);
    poke_cell(0x304, (uint32_t)-5);
    poke_cell(0x308, 255);
    poke_cell(0x30C, 'z');
    sk_guest_format(out, sizeof out, 0x100, 0x300, memory_byte);
    CHECK(!strcmp(out, "OUT OF MEMORY allocating: map (-5 bytes) ff z %"), "numbers, a character and a percent sign");
    poke_text(0x100, "Font data changed.\nPlease adjust %5.2d\tnow");
    poke_cell(0x300, 7);
    sk_guest_format(out, sizeof out, 0x100, 0x300, memory_byte);
    CHECK(!strchr(out, '\n') && !strchr(out, '\t') && strstr(out, "changed. Please") && strstr(out, " 7 "),
          "one line; flags and width are skipped");
}

static void test_message_text_is_bounded(void) {
    char out[16];
    memset(g_memory, 'a', sizeof g_memory - 1);
    g_memory[sizeof g_memory - 1] = 0;
    CHECK(sk_guest_format(out, sizeof out, 0, 0, memory_byte) == 15 && out[15] == 0, "a long format fits the buffer");
    poke_text(0x100, "%s");
    poke_cell(0x300, 0);
    sk_guest_format(out, sizeof out, 0x100, 0x300, memory_byte);
    CHECK(!strcmp(out, "(null)"), "a null string pointer");
    poke_text(0x100, "100%");
    CHECK(sk_guest_format(out, sizeof out, 0x100, 0x300, memory_byte) == 3 && !strcmp(out, "100"),
          "a format that ends inside a conversion stops there");
    CHECK(sk_guest_format(out, 0, 0x100, 0x300, memory_byte) == 0, "no room, no text");
}

int main(void) {
    test_opens_and_closes();
    test_state_changes_only();
    test_consecutive_openings();
    test_page_is_kept_in_range();
    test_flips_are_counted_while_it_is_up();
    test_log_is_optional();
    test_hud_is_hidden_over_the_journal();
    test_message_text();
    test_message_text_is_bounded();
    if (g_failed) {
        fprintf(stderr, "%d journal check(s) failed\n", g_failed);
        return 1;
    }
    printf("journal: all checks passed\n");
    return 0;
}
