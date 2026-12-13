#define _XOPEN_SOURCE_EXTENDED 1
#include "mm-client-load-keys.hpp"
#include <cstdio>
#include <cstdlib>
#include <iostream>

using namespace mm_client_load;

int main() {
    // No interactive terminal or live service required: feed actual escape
    // sequences into a private ncurses screen using temporary streams.
    FILE *input = tmpfile(), *output = tmpfile();
    if (!input || !output) return EXIT_FAILURE;
    const char sequences[] = "\033[1;2A\033[1;2B\033[1;5A\033[1;5B\033OA\033OBq";
    if (fwrite(sequences, 1, sizeof(sequences)-1, input) != sizeof(sequences)-1) return EXIT_FAILURE;
    rewind(input);
    SCREEN *screen = newterm("xterm", output, input);
    if (!screen) return EXIT_FAILURE;
    set_term(screen);
    keypad(stdscr, TRUE);
    register_keys();
    wtimeout(stdscr, 100);
    const Key expected[] = {Key::CpuUp, Key::CpuDown, Key::RamUp, Key::RamDown, Key::None, Key::None, Key::None};
    bool passed = true;
    for (unsigned i = 0; i < sizeof(expected)/sizeof(*expected); ++i) {
        wint_t key = 0;
        const int result = get_wch(&key);
        if (result == ERR || decode_key(result, key) != expected[i] ||
            (i == 4 && key != KEY_UP) || (i == 5 && key != KEY_DOWN) ||
            (i == 6 && (result != OK || key != L'q'))) {
            std::cerr << "wrong key at index " << i << ": " << result << '/' << key << '\n';
            passed = false;
            break;
        }
    }
    endwin(); delscreen(screen); fclose(input); fclose(output);
    if (passed) std::cout << "modified arrow sequences and unchanged ordinary keys: PASS\n";
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
