#define _POSIX_C_SOURCE 200809L
#include "s3.h"
#include "parser.h"
#include "jobs.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

struct shell_state shell_state;
static char *previous_directory;

struct expanded_command
{
    char **args;
    size_t arg_count;
    char **filenames;
};

static const char *const builtin_names[] = {
    "cd", "exit", "jobs", "fg", "bg", "wait", "history", NULL,
};

// names used when completing a builtin command
const char *const *shell_builtin_names(void)
{
    return builtin_names;
}

// set up the shell before reading commands
int shell_init(int interactive)
{
    memset(&shell_state, 0, sizeof(shell_state));
    shell_state.terminal_fd = -1;
    shell_state.interactive = interactive;
    if (!jobs_init())
    {
        return 0;
    }
    if (interactive)
    {
        input_init();
    }
    return 1;
}

// stop our jobs and release the memory used by the shell
void shell_cleanup(void)
{
    jobs_shutdown();
    if (shell_state.interactive)
    {
        input_cleanup();
    }
    if (shell_state.terminal_fd != -1)
    {
        close(shell_state.terminal_fd);
    }
    free(previous_directory);
    previous_directory = NULL;
}

// check that the command will fit before copying it
int command_line_fits(const char *line)
{
    if (strlen(line) >= MAX_LINE)
    {
        fprintf(stderr, "s3: command line too long\n");
        return 0;
    }
    return 1;
}

// check whether this command is handled by the shell itself
static int is_builtin(const char *name)
{
    for (size_t i = 0; builtin_names[i] != NULL; i++)
    {
        if (strcmp(name, builtin_names[i]) == 0)
        {
            return 1;
        }
    }
    return 0;
}

// change the folder used by the shell
static int change_directory(char **args, size_t arg_count)
{
    if (arg_count > 2)
    {
        fprintf(stderr, "cd: too many arguments\n");
        return 1;
    }
    char current[PATH_MAX];
    if (getcwd(current, sizeof(current)) == NULL)
    {
        perror("cd: getcwd");
        return 1;
    }
    const char *directory;
    if (arg_count == 1)
    {
        directory = getenv("HOME");
    }
    else
    {
        directory = args[1];
    }
    if (arg_count == 1 && directory == NULL)
    {
        fprintf(stderr, "cd: HOME is not set\n");
        return 1;
    }
    int print_directory = arg_count == 2 && strcmp(args[1], "-") == 0;
    if (print_directory)
    {
        if (previous_directory == NULL)
        {
            fprintf(stderr, "cd: no previous directory\n");
            return 1;
        }
        directory = previous_directory;
    }
    char *saved_directory = strdup(current);
    if (saved_directory == NULL)
    {
        perror("cd");
        return 1;
    }
    if (chdir(directory) == -1)
    {
        perror("cd");
        free(saved_directory);
        return 1;
    }
    if (print_directory)
    {
        char changed[PATH_MAX];
        if (getcwd(changed, sizeof(changed)) != NULL)
        {
            puts(changed);
        }
    }
    // only update the previous folder after changing directory succeeds
    free(previous_directory);
    previous_directory = saved_directory;
    return 0;
}

// choose the exit code and tell main to stop
static int exit_builtin(char **args, size_t arg_count)
{
    int result = shell_state.last_status;
    if (arg_count > 1)
    {
        char *end;
        errno = 0;
        long long value = strtoll(args[1], &end, 10);
        if (errno || end == args[1] || *end)
        {
            fprintf(stderr, "exit: numeric argument required\n");
            shell_state.exit_requested = 1;
            shell_state.exit_status = 2;
            return 2;
        }
        if (arg_count > 2)
        {
            fprintf(stderr, "exit: too many arguments\n");
            return 1;
        }
        result = (unsigned char)value;
    }
    shell_state.exit_requested = 1;
    shell_state.exit_status = result;
    return result;
}

// run the matching builtin instead of starting another program
static int execute_builtin(char **args, size_t arg_count)
{
    if (strcmp(args[0], "cd") == 0)
    {
        return change_directory(args, arg_count);
    }
    if (strcmp(args[0], "exit") == 0)
    {
        return exit_builtin(args, arg_count);
    }
    if (strcmp(args[0], "history") == 0)
    {
        if (arg_count != 1)
        {
            fprintf(stderr, "history: no arguments expected\n");
            return 2;
        }
        return input_show_history();
    }
    if (arg_count > 2 || (strcmp(args[0], "jobs") == 0 && arg_count != 1))
    {
        fprintf(stderr, "%s: too many arguments\n", args[0]);
        return 2;
    }
    const char *job_argument = NULL;
    if (arg_count == 2)
    {
        job_argument = args[1];
    }
    if (strcmp(args[0], "jobs") == 0)
    {
        return jobs_list();
    }
    if (strcmp(args[0], "fg") == 0)
    {
        return jobs_foreground(job_argument);
    }
    if (strcmp(args[0], "bg") == 0)
    {
        return jobs_background(job_argument);
    }
    return jobs_wait_builtin(job_argument);
}

// make room for one more argument and copy its text
static int add_argument(char ***items, size_t *count, const char *text)
{
    if (*count >= 8192)
    {
        fprintf(stderr, "s3: too many expanded arguments\n");
        return 0;
    }
    char *copy = strdup(text);
    if (copy == NULL)
    {
        return 0;
    }
    char **new_items = realloc(*items, (*count + 2) * sizeof(*new_items));
    if (new_items == NULL)
    {
        free(copy);
        return 0;
    }
    *items = new_items;
    new_items[*count] = copy;
    (*count)++;
    new_items[*count] = NULL;
    return 1;
}

// release each argument and then the array holding them
static void free_arguments(char **items, size_t count)
{
    for (size_t i = 0; i < count; i++)
    {
        free(items[i]);
    }
    free(items);
}

// replace unquoted wildcards with matching filenames
static int expand_word(const struct word *word, char ***items, size_t *count)
{
    if (!word->has_glob)
    {
        return add_argument(items, count, word->text);
    }
    // glob finds the filenames matching the wildcard pattern
    glob_t matches = {0};
    int result = glob(word->pattern, 0, NULL, &matches);
    if (result == GLOB_NOMATCH)
    {
        globfree(&matches);
        return add_argument(items, count, word->text);
    }
    if (result != 0)
    {
        fprintf(stderr, "s3: wildcard expansion failed\n");
        globfree(&matches);
        return 0;
    }
    int success = 1;
    for (size_t i = 0; i < matches.gl_pathc && success; i++)
    {
        success = add_argument(items, count, matches.gl_pathv[i]);
    }
    globfree(&matches);
    return success;
}

// release the expanded arguments and filenames for this pipeline
static void free_expanded(struct expanded_command *commands, const struct pipeline *pipeline)
{
    if (commands == NULL)
    {
        return;
    }
    for (size_t i = 0; i < pipeline->command_count; i++)
    {
        free_arguments(commands[i].args, commands[i].arg_count);
        if (commands[i].filenames != NULL)
        {
            for (size_t j = 0; j < pipeline->commands[i].redirection_count; j++)
            {
                free(commands[i].filenames[j]);
            }
            free(commands[i].filenames);
        }
    }
    free(commands);
}

// prepare the arguments and filenames before starting any programs
static struct expanded_command *expand_pipeline(const struct pipeline *pipeline)
{
    struct expanded_command *expanded = calloc(pipeline->command_count, sizeof(*expanded));
    if (expanded == NULL)
    {
        return NULL;
    }
    for (size_t i = 0; i < pipeline->command_count; i++)
    {
        const struct command *command = &pipeline->commands[i];
        for (size_t j = 0; j < command->word_count; j++)
        {
            if (!expand_word(&command->words[j], &expanded[i].args, &expanded[i].arg_count))
            {
                free_expanded(expanded, pipeline);
                return NULL;
            }
        }
        if (!command->redirection_count)
        {
            continue;
        }
        expanded[i].filenames = calloc(command->redirection_count, sizeof(char *));
        if (expanded[i].filenames == NULL)
        {
            free_expanded(expanded, pipeline);
            return NULL;
        }
        for (size_t j = 0; j < command->redirection_count; j++)
        {
            // copying a stream uses a descriptor number rather than a filename
            if (command->redirections[j].type == REDIR_DUP)
            {
                continue;
            }
            char **names = NULL;
            size_t count = 0;
            if (!expand_word(&command->redirections[j].filename, &names, &count) || count != 1)
            {
                fprintf(stderr, "s3: ambiguous redirection\n");
                free_arguments(names, count);
                free_expanded(expanded, pipeline);
                return NULL;
            }
            expanded[i].filenames[j] = names[0];
            free(names);
        }
    }
    return expanded;
}

// open each file and redirect input or output in the order written
static int apply_redirections(const struct command *command,
                              const struct expanded_command *expanded)
{
    for (size_t i = 0; i < command->redirection_count; i++)
    {
        enum redirection_type type = command->redirections[i].type;
        int target = command->redirections[i].target_fd;

        // copying happens here so the order of redirects still matters
        if (type == REDIR_DUP)
        {
            int source = command->redirections[i].source_fd;
            if (dup2(source, target) == -1)
            {
                perror("s3: duplicate stream");
                return 0;
            }
            continue;
        }

        int flags;

        // choose which stream to replace and how to open the file
        if (type == REDIR_IN)
        {
            flags = O_RDONLY;
        }
        else
        {
            flags = O_WRONLY | O_CREAT;
            if (type == REDIR_APPEND)
            {
                flags |= O_APPEND;
            }
            else
            {
                flags |= O_TRUNC;
            }
        }
        int fd = open(expanded->filenames[i], flags, 0644);
        if (fd == -1)
        {
            perror(expanded->filenames[i]);
            return 0;
        }
        if (fd != target)
        {
            // replace the stream with this file then close the extra handle
            if (dup2(fd, target) == -1)
            {
                perror("s3: dup2");
                close(fd);
                return 0;
            }
            close(fd);
        }
    }
    return 1;
}

// run a builtin in the main shell and restore its input and output afterwards
static int parent_builtin(const struct command *command, const struct expanded_command *expanded)
{
    // one slot each for standard input standard output and standard error
    int saved[3] = {-1, -1, -1};
    fflush(NULL);
    if (command->redirection_count)
    {
        // keep copies so the prompt can use the terminal again afterwards
        for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; fd++)
        {
            // keep the saved copies above the stream numbers we allow redirects to use
            saved[fd] = fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (saved[fd] == -1)
            {
                perror("s3: save standard streams");
                for (int previous = STDIN_FILENO; previous < fd; previous++)
                {
                    close(saved[previous]);
                }
                return 1;
            }
        }
    }
    int result = 1;
    if (apply_redirections(command, expanded))
    {
        result = execute_builtin(expanded->args, expanded->arg_count);
    }
    fflush(NULL);
    // put back all three streams after the builtin
    for (int i = STDIN_FILENO; i <= STDERR_FILENO; i++)
    {
        if (saved[i] == -1)
        {
            continue;
        }
        if (dup2(saved[i], i) == -1)
        {
            perror("s3: restore standard streams");
            result = 1;
        }
        close(saved[i]);
    }
    clearerr(stdin);
    clearerr(stdout);
    clearerr(stderr);
    return result;
}

static int execute_script(const struct script *script);

// set up one child process before running its command
static void execute_child(const struct command *command, const struct expanded_command *expanded,
                          int start_pipe[2], int ready_pipe[2], int previous_pipe_read,
                          int next_pipe[2], pid_t pgid,
                          int new_process_group, int background, int first_command)
{
    if (new_process_group && setpgid(0, pgid) == -1)
    {
        _exit(1);
    }
    jobs_restore_child_signals();
    close(start_pipe[1]);
    close(ready_pipe[0]);

    // read from the previous pipe if this is not the first command
    if (previous_pipe_read != -1)
    {
        if (dup2(previous_pipe_read, STDIN_FILENO) == -1)
        {
            _exit(1);
        }
        close(previous_pipe_read);
    }
    else if (first_command && background && !shell_state.interactive)
    {
        int fd = open("/dev/null", O_RDONLY);
        if (fd == -1 || dup2(fd, STDIN_FILENO) == -1)
        {
            _exit(1);
        }
        if (fd != STDIN_FILENO)
        {
            close(fd);
        }
    }
    // send output into the next pipe if there is another command
    if (next_pipe[1] != -1)
    {
        if (dup2(next_pipe[1], STDOUT_FILENO) == -1)
        {
            _exit(1);
        }
        close(next_pipe[1]);
    }
    if (next_pipe[0] != -1)
    {
        close(next_pipe[0]);
    }

    // tell the parent our signal handlers and pipe connections are ready
    char ready = 1;
    ssize_t written;
    do
    {
        written = write(ready_pipe[1], &ready, 1);
    } while (written == -1 && errno == EINTR);
    close(ready_pipe[1]);
    if (written != 1)
    {
        _exit(1);
    }

    // wait until the parent has set up the job and given it the terminal
    // closing the write end lets every child leave this read
    char ignored;
    while (read(start_pipe[0], &ignored, 1) == -1 && errno == EINTR)
    {
    }
    close(start_pipe[0]);
    if (shell_state.terminal_fd != -1)
    {
        close(shell_state.terminal_fd);
        shell_state.terminal_fd = -1;
    }
    shell_state.interactive = 0;
    shell_state.subshell = 1;
    shell_state.interrupted = 0;
    shell_state.exit_requested = 0;

    // a file redirect can replace the pipe input or output set up above
    if (!apply_redirections(command, expanded))
    {
        _exit(1);
    }
    if (command->group != NULL)
    {
        // run the commands inside the brackets in this child
        jobs_detach_after_fork();
        int result = execute_script(command->group);
        jobs_shutdown();
        fflush(NULL);
        if (shell_state.exit_requested)
        {
            result = shell_state.exit_status;
        }
        _exit(result);
    }
    if (expanded->arg_count && is_builtin(expanded->args[0]))
    {
        int result = execute_builtin(expanded->args, expanded->arg_count);
        fflush(NULL);
        _exit(result);
    }
    // replace this child with the requested program
    // reaching the next line means starting the program failed
    execvp(expanded->args[0], expanded->args);
    int error = errno;
    perror(expanded->args[0]);
    if (error == ENOENT)
    {
        _exit(127);
    }
    _exit(126);
}

// start every command in the pipeline before waiting for them
static int execute_pipeline(const struct pipeline *pipeline)
{
    struct expanded_command *expanded = expand_pipeline(pipeline);
    if (expanded == NULL)
    {
        return 1;
    }
    if (!pipeline->background && pipeline->command_count == 1 &&
        pipeline->commands[0].group == NULL && expanded[0].arg_count &&
        is_builtin(expanded[0].args[0]))
    {
        // cd must run here so it changes the folder of the main shell
        int result = parent_builtin(&pipeline->commands[0], &expanded[0]);
        free_expanded(expanded, pipeline);
        return result;
    }

    pid_t *pids = calloc(pipeline->command_count, sizeof(*pids));
    int start_pipe[2];
    if (pids == NULL || pipe(start_pipe) == -1)
    {
        perror("s3: pipeline setup");
        free(pids);
        free_expanded(expanded, pipeline);
        return 1;
    }
    int ready_pipe[2];
    if (pipe(ready_pipe) == -1)
    {
        perror("s3: pipeline readiness");
        close(start_pipe[0]);
        close(start_pipe[1]);
        free(pids);
        free_expanded(expanded, pipeline);
        return 1;
    }
    int new_process_group = shell_state.interactive || pipeline->background;
    pid_t pgid = getpgrp();
    if (new_process_group)
    {
        pgid = 0;
    }
    int previous_pipe_read = -1;
    size_t launched = 0;
    int failed = 0;
    fflush(NULL);
    for (size_t i = 0; i < pipeline->command_count; i++)
    {
        int next_pipe[2] = {-1, -1};
        if (i + 1 < pipeline->command_count && pipe(next_pipe) == -1)
        {
            perror("s3: pipe");
            failed = 1;
            break;
        }
        // fork returns zero in the child and its process id in the parent
        pid_t pid = fork();
        if (pid == -1)
        {
            perror("s3: fork");
            if (next_pipe[0] != -1)
            {
                close(next_pipe[0]);
            }
            if (next_pipe[1] != -1)
            {
                close(next_pipe[1]);
            }
            failed = 1;
            break;
        }
        if (pid == 0)
        {
            execute_child(&pipeline->commands[i], &expanded[i], start_pipe, ready_pipe,
                          previous_pipe_read, next_pipe, pgid, new_process_group,
                          pipeline->background, i == 0);
        }
        if (new_process_group)
        {
            // keep all commands in this pipeline in the same process group
            if (!pgid)
            {
                pgid = pid;
            }
            if (setpgid(pid, pgid) == -1 && errno != EACCES && errno != ESRCH)
            {
                perror("s3: setpgid");
                failed = 1;
            }
        }
        pids[launched] = pid;
        launched++;
        if (previous_pipe_read != -1)
        {
            close(previous_pipe_read);
        }
        if (next_pipe[1] != -1)
        {
            close(next_pipe[1]);
        }
        previous_pipe_read = next_pipe[0];
        if (failed)
        {
            break;
        }
    }
    if (previous_pipe_read != -1)
    {
        close(previous_pipe_read);
    }
    close(start_pipe[0]);
    close(ready_pipe[1]);
    // do not hand the terminal to children until all of them can receive signals
    for (size_t i = 0; !failed && i < launched; i++)
    {
        char ready;
        ssize_t received;
        do
        {
            received = read(ready_pipe[0], &ready, 1);
        } while (received == -1 && errno == EINTR);
        if (received != 1)
        {
            failed = 1;
        }
    }
    close(ready_pipe[0]);
    struct job *job = NULL;
    if (!failed)
    {
        job = jobs_add(pgid, pids, launched, pipeline->text, pipeline->background);
    }
    if (job == NULL)
    {
        if (!failed)
        {
            perror("s3: job allocation");
        }
        for (size_t i = 0; i < launched; i++)
        {
            kill(pids[i], SIGTERM);
        }
        close(start_pipe[1]);
        for (size_t i = 0; i < launched; i++)
        {
            while (waitpid(pids[i], NULL, 0) == -1 && errno == EINTR)
            {
            }
        }
        free(pids);
        free_expanded(expanded, pipeline);
        return 1;
    }
    if (!pipeline->background && shell_state.interactive)
    {
        jobs_give_terminal(pgid);
    }
    // the job is ready so let the children start running
    close(start_pipe[1]);
    free(pids);
    free_expanded(expanded, pipeline);

    if (pipeline->background)
    {
        // return to the prompt without waiting for this job
        if (shell_state.interactive)
        {
            printf("[%d] %ld\n", job->id, (long)job->pgid);
        }
        return 0;
    }
    int result = jobs_wait(job, 1, 0);
    if (jobs_completed(job))
    {
        jobs_remove(job);
    }
    return result;
}

// check the last result before running the next pipeline in this chain
static int execute_chain(const struct command_chain *chain)
{
    int result = shell_state.last_status;
    for (size_t i = 0; i < chain->count; i++)
    {
        if (shell_state.exit_requested || shell_state.interrupted)
        {
            break;
        }
        const struct pipeline *pipeline = &chain->pipelines[i];
        if (pipeline->condition == RUN_IF_SUCCESS && result != 0)
        {
            continue;
        }
        if (pipeline->condition == RUN_IF_FAILURE && result == 0)
        {
            continue;
        }

        // skipped commands never expand wildcards or open redirect files
        jobs_reap();
        result = execute_pipeline(pipeline);
        shell_state.last_status = result;
    }
    return result;
}

// use one background job for the whole chain rather than just its last command
static int execute_background_chain(const struct command_chain *chain)
{
    if (chain->count == 1)
    {
        struct pipeline pipeline = chain->pipelines[0];
        pipeline.background = 1;
        return execute_pipeline(&pipeline);
    }

    // the child runs a foreground copy of the chain inside its own process group
    struct command_chain foreground_chain = *chain;
    foreground_chain.background = 0;

    struct script group = {0};
    group.chains = &foreground_chain;
    group.count = 1;

    struct command command = {0};
    command.group = &group;

    struct pipeline pipeline = {0};
    pipeline.commands = &command;
    pipeline.command_count = 1;
    pipeline.background = 1;
    pipeline.text = chain->text;
    return execute_pipeline(&pipeline);
}

// run each chain in order until we exit or press ctrl c
static int execute_script(const struct script *script)
{
    int result = shell_state.last_status;
    for (size_t i = 0; i < script->count; i++)
    {
        if (shell_state.exit_requested || shell_state.interrupted)
        {
            break;
        }
        const struct command_chain *chain = &script->chains[i];
        if (chain->background)
        {
            result = execute_background_chain(chain);
        }
        else
        {
            result = execute_chain(chain);
        }
        shell_state.last_status = result;
    }
    return result;
}

// parse the line then run the commands it contains
int run_batch(const char *line)
{
    if (!command_line_fits(line))
    {
        return 1;
    }
    struct script *script = parse_script(line);
    if (script == NULL)
    {
        shell_state.last_status = 2;
        return 2;
    }
    int result = execute_script(script);
    free_script(script);
    return result;
}
