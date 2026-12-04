#ifndef S3_H
#define S3_H

#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>
#include <termios.h>

#define MAX_LINE 1024
#define MAX_ARGS 128
#define MAX_PROMPT_LEN 4096

// information shared by the input code the executor and the job code
struct shell_state
{
    // these flags are one when the condition is true
    int interactive;
    int subshell;
    // result of the last command and the code to use when exiting
    int last_status;
    int exit_requested;
    int exit_status;
    // separate terminal handle and the process group of the shell
    int terminal_fd;
    pid_t pgid;
    struct termios terminal_modes;
    // signal handlers set these flags and normal code checks them
    volatile sig_atomic_t interrupted;
    volatile sig_atomic_t children_changed;
};

extern struct shell_state shell_state;

int shell_init(int interactive);
void shell_cleanup(void);
int command_line_fits(const char *line);
int read_command_line(char line[]);
int run_batch(const char *line);
void input_init(void);
void input_cleanup(void);
int input_show_history(void);
const char *const *shell_builtin_names(void);

#endif
