#define _POSIX_C_SOURCE 200809L
#include "s3.h"
#include <errno.h>
#include <signal.h>
#include <ctype.h>

static volatile sig_atomic_t interrupted = 0;

static void handle_interrupt(int signal_number)
{
    (void)signal_number;
    interrupted = 1;
}

int setup_interrupt_handling(void)
{
    struct sigaction action = {0};
    action.sa_handler = handle_interrupt;
    sigemptyset(&action.sa_mask);
    /* Do not restart fgets: Ctrl+C must discard the current input line. */
    if (sigaction(SIGINT, &action, NULL) == -1) {
        perror("sigaction");
        return 0;
    }
    return 1;
}

void wait_for_child(pid_t pid)
{
    while (waitpid(pid, NULL, 0) == -1) {
        if (errno != EINTR) {
            perror("waitpid");
            break;
        }
    }
}

void construct_shell_prompt(char shell_prompt[])
{
    char directory[MAX_PROMPT_LEN];

    if (getcwd(directory, sizeof(directory)) == NULL) {
        strcpy(shell_prompt, "[s3]$ ");
        return;
    }

    snprintf(shell_prompt, MAX_PROMPT_LEN,
             "[%s s3]$ ", directory);
}

/* All command buffers reserve MAX_LINE bytes for the original input,
 * including its terminating null character. Check before copying or splitting. */
int command_line_fits(const char *line)
{
    if (strlen(line) >= MAX_LINE) {
        fprintf(stderr, "s3: command line too long\n");
        return 0;
    }
    return 1;
}

///Prints a shell prompt and reads input from the user
int read_command_line(char line[])
{
    if (interrupted) {
        interrupted = 0;
        putchar('\n');
    }
    if (isatty(STDIN_FILENO)) {
        char shell_prompt[MAX_PROMPT_LEN];
        construct_shell_prompt(shell_prompt);
        printf("%s", shell_prompt);
        fflush(stdout);
    }
    if (!fgets(line, MAX_LINE, stdin)) {
        if (interrupted || (ferror(stdin) && errno == EINTR)) {
            clearerr(stdin);
            interrupted = 0;
            line[0] = '\0';
            putchar('\n');
            return 1;
        }
        if (ferror(stdin))
            perror("s3: input");
        return 0;
    }
    size_t n = strlen(line);
    if (n && line[n - 1] == '\n') {
        line[n - 1] = '\0';
    } else if (!feof(stdin)) {
        int c = getchar();
        if (c != '\n' && c != EOF) {
            while ((c = getchar()) != '\n' && c != EOF) {}
            fprintf(stderr, "s3: command line too long\n");
            line[0] = '\0';
        }
    }
    if (interrupted) {
        clearerr(stdin);
        interrupted = 0;
        line[0] = '\0';
        putchar('\n');
    }
    return 1;
}

/* Token text is packed back into line. Operator tokens use stable addresses
 * so a quoted or escaped ">" remains an ordinary argument. */
static char input_operator[] = "<";
static char output_operator[] = ">";
static char append_operator[] = ">>";

int parse_command(char line[], char *args[], int *argsc)
{
    char source[MAX_LINE];
    *argsc = 0;
    args[0] = NULL;
    if (!command_line_fits(line)) return 0;
    strcpy(source, line);
    char *read = source;
    char *write = line;
    *argsc = 0;
    while (*read) {
        while (*read == ' ' || *read == '\t' || *read == '\r') read++;
        if (!*read) break;
        if (*argsc == MAX_ARGS - 1) {
            fprintf(stderr, "s3: too many arguments\n");
            return 0;
        }
        if (*read == '<' || *read == '>') {
            char op = *read++;
            if (op == '<') args[(*argsc)++] = input_operator;
            else if (*read == '>') {
                read++;
                args[(*argsc)++] = append_operator;
            } else args[(*argsc)++] = output_operator;
            continue;
        }
        args[(*argsc)++] = write;
        char quote = 0;
        while (*read) {
            char c = *read;
            if (!quote && (c == ' ' || c == '\t' || c == '\r' || c == '<' || c == '>')) break;
            read++;
            if (!quote && (c == '\'' || c == '"')) quote = c;
            else if (quote && c == quote) quote = 0;
            else if (c == '\\' && quote != '\'') {
                if (!*read) {
                    fprintf(stderr, "s3: unfinished escape\n");
                    return 0;
                }
                /* In double quotes, only shell-special characters lose the slash. */
                if (quote == '"' && *read != '"' && *read != '\\' && *read != '$' && *read != '`')
                    *write++ = c;
                *write++ = *read++;
            } else *write++ = c;
        }
        if (quote) {
            fprintf(stderr, "s3: unmatched quote\n");
            return 0;
        }
        *write++ = '\0';
    }
    args[*argsc] = NULL;
    return 1;
}

// ---------- Redirection ----------

// True if the line has a < or >
int command_with_redirection(char line[])
{
    char quote = 0;
    for (const char *p = line; *p; p++) {
        if (*p == '\\' && quote != '\'' && p[1]) { p++; continue; }
        if (quote) { if (*p == quote) quote = 0; }
        else if (*p == '\'' || *p == '"') quote = *p;
        else if (*p == '<' || *p == '>') return 1;
    }
    return 0;
}

// Returns index of the operator (-1 if none), sets *type to which one
// e.g. "sort > out.txt" -> returns 1, type = REDIR_OUT
int find_redirection(char *args[], int argsc, enum RedirType *type)
{
    for (int i = 0; i < argsc; i++)
    {
        if (args[i] == input_operator)  { *type = REDIR_IN;     return i; }
        if (args[i] == output_operator)  { *type = REDIR_OUT;    return i; }
        if (args[i] == append_operator) { *type = REDIR_APPEND; return i; }
    }
    *type = REDIR_NONE;
    return -1;
}

///Launch related functions
void child(char *args[], int argsc)
{
    ///Implement this function:

    ///Use execvp to load the binary
    ///of the command specified in args[ARG_PROGNAME].
    ///For reference, see the code in lecture 3.

    (void)argsc;
    /* External programs must receive normal Ctrl+C termination behavior. */
    struct sigaction action = {0};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) == -1) {
        perror("sigaction");
        _exit(1);
    }
    if (interrupted) _exit(130);
    execvp(args[ARG_PROGNAME],args);
    perror(args[ARG_PROGNAME]);
    exit(1);

}

void launch_program(char *args[], int argsc)
{
    if (args[0] == NULL){
        return;
    }
    if (strcmp(args[0],"exit") == 0){
        exit(0);
    }

    if (strcmp(args[0], "cd") == 0) {
        static char previous_directory[MAX_LINE] = "";
        char current_directory[MAX_LINE];

        if (argsc > 2) {
            fprintf(stderr, "cd: too many arguments\n");
            return;
        }

        if (getcwd(current_directory, sizeof(current_directory)) == NULL) {
            perror("cd: getcwd");
            return;
        }

        char *directory;

        if (argsc == 1) {
            directory = getenv("HOME");
            if (directory == NULL) {
                fprintf(stderr, "cd: HOME is not set\n");
                return;
            }
        } else if (strcmp(args[1], "-") == 0) {
            if (previous_directory[0] == '\0') {
                fprintf(stderr, "cd: no previous directory\n");
                return;
            }
            directory = previous_directory;
        } else {
            directory = args[1];
        }

        if (chdir(directory) == -1) {
            perror("cd");
        } else {
            // Save the old path only if the change succeeded.
            strcpy(previous_directory, current_directory);
        }

        return;
    }

    int rc = fork();
    if (rc<0) {
        perror("fork failed");
        return; // don't kill the shell if fork fails
    }
    else if (rc==0){
        child(args, argsc);
    }
    else{
        wait_for_child(rc);
    }
}

static char *find_separator(char *line, char sep)
{
    char quote = 0;
    int depth = 0;

    for (char *p = line; *p != '\0'; p++) {
        if (*p == '\\' && quote != '\'' && p[1] != '\0') {
            p++;
            continue;
        }

        if (quote != 0) {
            if (*p == quote) {
                quote = 0;
            }
            continue;
        }

        if (*p == '\'' || *p == '"') {
            quote = *p;
        } else if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            depth--;
        } else if (*p == sep && depth == 0) {
            return p;
        }
    }

    return NULL;
}

int split_pipeline(char *line, char *commands[], int capacity, char sep)
{
    int count = 0;
    char *remaining = line;

    while (1) {
        if (count == capacity) {
            fprintf(stderr, "s3: too many pipeline commands\n");
            return -1;
        }

        commands[count] = remaining;
        count++;

        char *separator = find_separator(remaining, sep);

        if (separator == NULL) {
            break;
        }

        *separator = '\0';
        remaining = separator + 1;
    }

    return count;
}

int command_with_pipe(char *line)
{
    return find_separator(line, '|') != NULL;
}

/* Find the matching outer parenthesis, leaving any redirection suffix intact.
 * Return -1 for an unterminated group, 0 for a normal command, 1 for a group. */
static int command_is_subshell(char *line, int *start, int *end)
{
    int i = 0;
    while (isspace((unsigned char)line[i])) i++;
    if (line[i] != '(') return 0;

    *start = i;
    int depth = 0;
    char quote = 0;
    for (; line[i] != '\0'; i++) {
        char c = line[i];
        if (c == '\\' && quote != '\'' && line[i + 1] != '\0') {
            i++;
            continue;
        }
        if (quote != 0) {
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '\'' || c == '"') quote = c;
        else if (c == '(') depth++;
        else if (c == ')' && --depth == 0) {
            *end = i;
            return 1;
        }
    }

    fprintf(stderr, "s3: unterminated subshell\n");
    return -1;
}

struct PipelineCommand {
    char text[2 * MAX_LINE];
    char *args[MAX_ARGS];
    int argsc;
    pid_t pid;
    enum RedirType redir_type;
    char *filename;
    char *subshell;
};

int prepare_pipeline(char *commands[],
                     struct PipelineCommand parsed[],
                     int count)
{
    for (int i = 0; i < count; i++) {
        if (!command_line_fits(commands[i])) return 0;
        strcpy(parsed[i].text, commands[i]);

        parsed[i].subshell = NULL;
        int start, end;
        int grouped = command_is_subshell(parsed[i].text, &start, &end);
        if (grouped < 0) return 0;
        if (grouped) {
            parsed[i].text[end] = '\0';
            parsed[i].subshell = &parsed[i].text[start + 1];
            parsed[i].redir_type = REDIR_NONE;
            parsed[i].filename = NULL;

            char *inner = parsed[i].subshell;
            while (isspace((unsigned char)*inner)) inner++;
            if (*inner == '\0') {
                fprintf(stderr, "s3: empty subshell\n");
                return 0;
            }

            /* Parse only the suffix: inner commands retain their own redirects. */
            if (!parse_command(&parsed[i].text[end + 1],
                               parsed[i].args, &parsed[i].argsc)) return 0;
            if (parsed[i].argsc != 0) {
                enum RedirType extra_type;
                if (parsed[i].argsc != 2 ||
                    find_redirection(parsed[i].args, parsed[i].argsc,
                                     &parsed[i].redir_type) != 0 ||
                    find_redirection(parsed[i].args + 1, 1, &extra_type) != -1) {
                    fprintf(stderr, "s3: expected one redirection after subshell\n");
                    return 0;
                }
                parsed[i].filename = parsed[i].args[1];
            }
            continue;
        }

        if (!parse_command(parsed[i].text,
                           parsed[i].args,
                           &parsed[i].argsc)) {
            return 0;
        }

        parsed[i].redir_type = REDIR_NONE;
        parsed[i].filename = NULL;

        int redir_index = find_redirection(
            parsed[i].args,
            parsed[i].argsc,
            &parsed[i].redir_type
        );

        if (redir_index != -1) {
            if (redir_index == 0 ||
                redir_index + 1 >= parsed[i].argsc) {
                fprintf(stderr, "s3: invalid redirection\n");
                return 0;
            }

            enum RedirType extra_type;

            if (find_redirection(
                    parsed[i].args + redir_index + 1,
                    parsed[i].argsc - redir_index - 1,
                    &extra_type) != -1) {
                fprintf(stderr, "s3: only one redirection per command is supported\n");
                return 0;
            }

            parsed[i].filename = parsed[i].args[redir_index + 1];
            for (int j = redir_index; j < parsed[i].argsc - 2; j++) {
                parsed[i].args[j] = parsed[i].args[j + 2];
            }

            parsed[i].argsc -= 2;
            parsed[i].args[parsed[i].argsc] = NULL;
        }

        if (parsed[i].argsc == 0) {
            fprintf(stderr, "s3: missing command beside pipe\n");
            return 0;
        }
    }

    return 1;
}

/* Called only in a child, after its pipeline connections are installed. */
static void redirect_stream(enum RedirType type, char *filename)
{
    if (type == REDIR_NONE) return;
    int fd;
    if (type == REDIR_IN)
        fd = open(filename, O_RDONLY);                            // <
    else if (type == REDIR_OUT)
        fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);  // >  overwrite
    else
        fd = open(filename, O_WRONLY | O_CREAT | O_APPEND, 0644); // >> append

    if (fd < 0)
    {
        perror(filename);
        _exit(1);
    }

    int slot = (type == REDIR_IN) ? STDIN_FILENO : STDOUT_FILENO;
    if (dup2(fd, slot) < 0) {
        perror("dup2");
        close(fd);
        _exit(1);
    }
    close(fd);      // don't need the extra fd anymore

}

void launch_pipeline(char *line)
{
    if (!command_line_fits(line)) return;
    char *commands[MAX_LINE];

    int count = split_pipeline(line, commands, MAX_LINE, '|');

    if (count == -1) {
        return;
    }

    struct PipelineCommand *parsed =
        calloc(count, sizeof(struct PipelineCommand));

    if (parsed == NULL) {
        perror("pipeline allocation");
        return;
    }

    if (!prepare_pipeline(commands, parsed, count)) {
        free(parsed);
        return;
    }

    int previous_read = -1;
    int launched = 0;

    for (int i = 0; i < count; i++) {
        if (interrupted) break;
        int next_pipe[2] = {-1, -1};

        if (i < count - 1) {
            if (pipe(next_pipe) == -1) {
                perror("pipe");
                break;
            }
        }

        pid_t pid = fork();

        if (pid < 0) {
            perror("fork");

            if (next_pipe[0] != -1) close(next_pipe[0]);
            if (next_pipe[1] != -1) close(next_pipe[1]);

            break;
        }

        if (pid == 0) {
            // Read from the previous program, if there is one.
            if (previous_read != -1) {
                if (dup2(previous_read, STDIN_FILENO) == -1) {
                    perror("dup2");
                    _exit(1);
                }
            }

            // Write to the next program, if there is one.
            if (next_pipe[1] != -1) {
                if (dup2(next_pipe[1], STDOUT_FILENO) == -1) {
                    perror("dup2");
                    _exit(1);
                }
            }

            if (previous_read != -1) close(previous_read);
            if (next_pipe[0] != -1) close(next_pipe[0]);
            if (next_pipe[1] != -1) close(next_pipe[1]);

            /* The pipeline child already has its input/output connected.
             * Execute grouped commands here without reloading the shell. */
            if (parsed[i].subshell != NULL) {
                redirect_stream(parsed[i].redir_type, parsed[i].filename);
                run_batch(parsed[i].subshell);
                _exit(0);
            }

            if (parsed[i].redir_type == REDIR_NONE) {
                child(parsed[i].args, parsed[i].argsc);
            } else {
                child_with_redirection(
                    parsed[i].args,
                    parsed[i].argsc,
                    parsed[i].redir_type,
                    parsed[i].filename
                );
            }
            _exit(1);
        }

        // Only the parent reaches here.
        parsed[i].pid = pid;
        launched++;

        if (previous_read != -1) {
            close(previous_read);
        }

        if (next_pipe[1] != -1) {
            close(next_pipe[1]);
        }

        previous_read = next_pipe[0];
    }

    if (previous_read != -1) {
        close(previous_read);
    }

    for (int i = 0; i < launched; i++) {
        wait_for_child(parsed[i].pid);
    }
    free(parsed);
}

void child_with_redirection(char *args[], int argsc, enum RedirType type, char *filename)
{
    redirect_stream(type, filename);
    child(args, argsc);
}

void launch_program_with_redirection(char *args[], int argsc)
{
    enum RedirType type;
    int i = find_redirection(args, argsc, &type);

    if (i < 0) {
        launch_program(args, argsc);
        return;
    }
    /* This stage supports one redirection per command. Reject extras rather
     * than silently executing a different command. */
    if (i == 0 || i + 1 >= argsc ||
        args[i + 1] == input_operator || args[i + 1] == output_operator ||
        args[i + 1] == append_operator) {
        fprintf(stderr, "s3: syntax error near redirection\n");
        return;
    }
    for (int j = i + 2; j < argsc; j++) {
        if (args[j] == input_operator || args[j] == output_operator || args[j] == append_operator) {
            fprintf(stderr, "s3: only one redirection is supported\n");
            return;
        }
    }
    char *filename = args[i + 1];
    /* Keep ordinary arguments following the filename. */
    for (int j = i; j + 2 <= argsc; j++) args[j] = args[j + 2];
    argsc -= 2;

    int rc = fork();
    if (rc < 0) {
        perror("fork failed");
        return;
    }
    if (rc == 0)
        child_with_redirection(args, argsc, type, filename);
    else
        wait_for_child(rc);
}


static void run_command(char *line){
    char *args[MAX_ARGS];
    int argsc;

    if (command_with_pipe(line)) {
        launch_pipeline(line);
        return;
    }

    int start, end;
    int grouped = command_is_subshell(line, &start, &end);
    if (grouped < 0) return;
    if (grouped) {
        /* Reuse the same grouped-command handling for a single pipeline stage. */
        launch_pipeline(line);
        return;
    }

    int redirected = command_with_redirection(line);
    if (!parse_command(line, args, &argsc) || argsc == 0)
        return;
    if (redirected)
        launch_program_with_redirection(args, argsc);
    else
        launch_program(args, argsc);
    
}

void run_batch(char *line){
    if (!command_line_fits(line)) return;
    char *pieces[MAX_ARGS];
    int count = split_pipeline(line, pieces, MAX_ARGS, ';');
    if (count == -1){
        return;
    }
    for (int i = 0; i<count; i++){
        if (interrupted) break;
        run_command(pieces[i]);
    }

}
