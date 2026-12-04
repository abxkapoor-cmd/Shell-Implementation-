#include "s3.h"
#include <string.h>
#include <unistd.h>

// start the shell and keep reading commands until we exit
int main(int argc, char *argv[])
{
    const char *command = NULL;

    // a supplied command runs once instead of opening the prompt
    if (argc == 2)
    {
        command = argv[1];
    }
    else if (argc == 3 && strcmp(argv[1], "-c") == 0)
    {
        command = argv[2];
    }
    else if (argc != 1)
    {
        fprintf(stderr, "usage: %s [-c] [command]\n", argv[0]);
        return 2;
    }
    if (command != NULL && !command_line_fits(command))
    {
        return 1;
    }

    // interactive means we are reading from the terminal
    int interactive = 0;
    if (command == NULL && isatty(STDIN_FILENO))
    {
        interactive = 1;
    }
    if (!shell_init(interactive))
    {
        return 1;
    }

    if (command != NULL)
    {
        run_batch(command);
    }
    else
    {
        // leave room for the zero byte marking the end of the line
        char line[MAX_LINE];
        while (!shell_state.exit_requested && read_command_line(line))
        {
            if (line[0] != '\0')
            {
                run_batch(line);
            }
        }
    }

    // use the requested exit code or the result of the last command
    int result = shell_state.last_status;
    if (shell_state.exit_requested)
    {
        result = shell_state.exit_status;
    }
    if (ferror(stdin))
    {
        result = 1;
    }

    // stop our remaining jobs before the shell finishes
    shell_cleanup();
    return result;
}
