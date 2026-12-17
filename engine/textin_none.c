/*
 * Tough text input on a computer (Windows, macOS, Linux): the keyboard is already there, so opening the field only
 * starts it; the letters come in through the platform's key events (core.c). Linked only into a game that calls
 * text_input_begin.
 */
#include "tough.h"

int text_input_begin(const char *title, const char *initial, int max_letters) {
    (void)title;
    text_input_start(initial, max_letters);
    return 1;
}

void text_input_end(void) { tough_ti_open = 0; }
