/* The texts the original executable shows itself, in the language the player chose. The lifted routines keep their buffers,
 * ABI and control characters: only the text inside them is replaced, from a table keyed by the routine's own English text.
 *
 *  - The message boxes 0x41AF20 (fatal error) and 0x41B000 (retry prompt) take a printf format on the stack, the first
 *    argument for the error box and the second for the prompt; the format becomes the translated one, which keeps the
 *    same conversions in the same order, drawn with the game's caption font.
 *  - The farewell at 0x434815 copies five 80-byte lines (death messages) onto the stack, or, after the last level, prints
 *    five lines of the data object (ending); both are written to the console, in its code page. A translated ending line
 *    can be longer than 80 bytes, so it is handed to the game as a separate string. */
#ifndef SK_EXIT_TEXT_H
#define SK_EXIT_TEXT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SK_EXIT_LINE_BYTES = 80,
    SK_EXIT_LINE_COUNT = 5,
    SK_EXIT_ENDING_FLAG_VA = 0x69CAF7, /* byte: non-zero after the last level */
    SK_EXIT_FORMAT_ERROR_ARG = 4,      /* bytes above the return address of 0x41AF20 */
    SK_EXIT_FORMAT_PROMPT_ARG = 8      /* ... of 0x41B000 */
};

/* The text in the target encoding for an English text: its length, or 0 when there is none or it does not fit `capacity`
 * (counting the terminator). */
typedef size_t (*sk_exit_text_translate_fn)(const char* english, char* out, size_t capacity);

/* `console` encodes for the console the executable's farewell is written to, `dialog` for the game's caption font. */
void sk_exit_text_set_translators(sk_exit_text_translate_fn console, sk_exit_text_translate_fn dialog);

/* A line the routine writes (leading and trailing line breaks and blanks stay), translated by its text between them.
 * Returns the new length, or 0 when the line stays as it is. */
size_t sk_exit_text_line(sk_exit_text_translate_fn translate, const char* line, char* out, size_t capacity);

/* One of the game's own messages is up and waits for a key: the port's panels must leave the screen and the keys to it. */
int sk_message_up(void);
/* Its text while it is up, else NULL: the game draws it in a text mode the port has no picture of. */
const char* sk_message_text(void);
void sk_message_set_log(void (*log)(const char* line));

/* tools/run_lift.py OVERRIDES: the lifted routine runs after the format argument was replaced. */
void sk_message_error(void (*lifted)(void));
void sk_message_prompt(void (*lifted)(void));

/* tools/run_lift.py INSTRUCTION_HOOKS: after the five lines were copied to the stack (0x434821) and after each
 * `mov eax, <ending line>` (0x43482C, 0x434836, 0x434840, 0x43484A, 0x434854). */
void sk_exit_text_death(void);
void sk_exit_text_ending(void);

#ifdef __cplusplus
}
#endif

#endif
