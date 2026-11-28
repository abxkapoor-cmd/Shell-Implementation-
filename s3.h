#ifndef _S3_H_
#define _S3_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

// buffer sizes
#define MAX_LINE 1024
#define MAX_ARGS 128
#define MAX_PROMPT_LEN 256

// argument positions
enum ArgIndex {
    ARG_PROGNAME,
    ARG_1,
    ARG_2,
    ARG_3,
};

enum RedirType {
    REDIR_NONE, // no operator
    REDIR_IN, // read input
    REDIR_OUT, // overwrite output
    REDIR_APPEND, // append output
};

// shell input and signals
int setup_interrupt_handling(void);
void wait_for_child(pid_t pid);
int command_line_fits(const char *line);
int read_command_line(char line[]);
void construct_shell_prompt(char shell_prompt[]);
int parse_command(char line[], char *args[], int *argsc);

// redirection
int command_with_redirection(char line[]);
void launch_program_with_redirection(char *args[], int argsc);
void child_with_redirection(char *args[], int argsc, enum RedirType type, char *filename);
int find_redirection(char *args[], int argsc, enum RedirType *type);

// child execution
void child(char *args[], int argsc);

// command execution
void launch_program(char *args[], int argsc);
int command_with_pipe(char *line);
void launch_pipeline(char *line);
void run_batch(char *line);
#endif
