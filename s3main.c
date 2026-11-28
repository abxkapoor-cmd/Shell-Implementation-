#include "s3.h"

int main(int argc, char *argv[])
{
    // leave room for parsed arguments
    char line[2 * MAX_LINE];

    if (argc > 1) {
        if (!command_line_fits(argv[1])) {
            return 1;
        }
        run_batch(argv[1]);
        return 0;
    }

    if (isatty(STDIN_FILENO) && !setup_interrupt_handling()) {
        return 1;
    }

    while (read_command_line(line)) {
        run_batch(line);
    }

    return ferror(stdin) ? 1 : 0;
}
