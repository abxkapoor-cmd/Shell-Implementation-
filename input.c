#define _POSIX_C_SOURCE 200809L
#include "s3.h"
#include "jobs.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <readline/readline.h>
#include <readline/history.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *history_path;
static char **completions;
static size_t completion_count;
static size_t completion_index;

// release the names saved for tab completion
static void clear_completions(void)
{
    for (size_t i = 0; i < completion_count; i++)
    {
        free(completions[i]);
    }
    free(completions);
    completions = NULL;
    completion_count = 0;
    completion_index = 0;
}

// save a matching name unless we already have it
static void add_completion(const char *name, const char *prefix)
{
    if (strncmp(name, prefix, strlen(prefix)) != 0 || completion_count >= 4096)
    {
        return;
    }
    for (size_t i = 0; i < completion_count; i++)
    {
        if (strcmp(name, completions[i]) == 0)
        {
            return;
        }
    }
    char *copy = strdup(name);
    if (copy == NULL)
    {
        return;
    }
    char **new_items = realloc(completions, (completion_count + 1) * sizeof(*new_items));
    if (new_items == NULL)
    {
        free(copy);
        return;
    }
    completions = new_items;
    completions[completion_count] = copy;
    completion_count++;
}

// put completion names in alphabetical order
static int compare_names(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

// look through one folder for executable files matching what we typed
static void add_program_completions(const char *folder, const char *text)
{
    DIR *entries = opendir(folder);
    if (entries == NULL)
    {
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(entries)) != NULL)
    {
        if (strncmp(entry->d_name, text, strlen(text)) != 0)
        {
            continue;
        }

        char program_path[PATH_MAX];
        int length = snprintf(program_path, sizeof(program_path), "%s/%s", folder, entry->d_name);
        if (length <= 0 || (size_t)length >= sizeof(program_path))
        {
            continue;
        }

        struct stat info;
        if (stat(program_path, &info) != 0 || !S_ISREG(info.st_mode))
        {
            continue;
        }
        if (access(program_path, X_OK) == 0)
        {
            add_completion(entry->d_name, text);
        }
    }
    closedir(entries);
}

// give readline one matching command name each time it asks
static char *command_completion(const char *text, int state)
{
    // zero means this is the first request so build the list of matches
    if (state == 0)
    {
        clear_completions();
        const char *const *builtins = shell_builtin_names();
        for (size_t i = 0; builtins[i] != NULL; i++)
        {
            add_completion(builtins[i], text);
        }
        const char *path_value = getenv("PATH");
        if (path_value == NULL)
        {
            path_value = "/bin:/usr/bin";
        }
        char *path = strdup(path_value);
        if (path != NULL)
        {
            char *directory = path;
            while (1)
            {
                // each colon separates two folders in the path
                char *next = strchr(directory, ':');
                if (next != NULL)
                {
                    *next = '\0';
                }

                const char *folder = directory;
                if (folder[0] == '\0')
                {
                    folder = ".";
                }
                add_program_completions(folder, text);

                if (next == NULL)
                {
                    break;
                }
                directory = next + 1;
            }
            free(path);
        }
        if (completion_count > 1)
        {
            qsort(completions, completion_count, sizeof(*completions), compare_names);
        }
    }
    if (completion_index < completion_count)
    {
        char *match = strdup(completions[completion_index]);
        completion_index++;
        return match;
    }
    clear_completions();
    return NULL;
}

// complete a command name at the start and filenames in its arguments
static char **complete_input(const char *text, int start, int end)
{
    (void)end;
    int previous = start - 1;
    while (previous >= 0 && isspace((unsigned char)rl_line_buffer[previous]))
    {
        previous--;
    }
    if (!strchr(text, '/') && (previous < 0 || strchr(";|&(", rl_line_buffer[previous])))
    {
        rl_attempted_completion_over = 1;
        return rl_completion_matches(text, command_completion);
    }
    rl_attempted_completion_over = 0;
    return NULL;
}

// check signal flags while readline is waiting for input
static int input_event(void)
{
    if (shell_state.children_changed)
    {
        jobs_reap();
    }
    if (shell_state.interrupted)
    {
        rl_replace_line("", 0);
        rl_done = 1;
    }
    return 0;
}

// load command history and set up readline
void input_init(void)
{
    using_history();
    // keep at most five hundred commands
    stifle_history(500);
    const char *history_file = getenv("S3_HISTORY_FILE");
    if (history_file == NULL)
    {
        history_file = ".s3_history";
    }
    if (*history_file)
    {
        if (*history_file == '/')
        {
            history_path = strdup(history_file);
        }
        else
        {
            // remember the full path so changing folder does not move the history file
            char directory[PATH_MAX];
            if (getcwd(directory, sizeof(directory)) != NULL)
            {
                size_t length = strlen(directory) + strlen(history_file) + 2;
                history_path = malloc(length);
                if (history_path != NULL)
                {
                    snprintf(history_path, length, "%s/%s", directory, history_file);
                }
            }
        }
        if (history_path != NULL)
        {
            int error = read_history(history_path);
            if (error && error != ENOENT)
            {
                fprintf(stderr, "s3: history: %s\n", strerror(error));
            }
        }
    }
    // use our own signal flags instead of letting readline install handlers
    rl_readline_name = "s3";
    rl_catch_signals = 0;
    rl_event_hook = input_event;
    rl_attempted_completion_function = complete_input;
    rl_completer_quote_characters = "\"'";
    rl_filename_quote_characters = " \t\n\\\"'@$><=;|&()[]{}";
}

// save the history and release the saved input data
void input_cleanup(void)
{
    if (history_path != NULL)
    {
        int error = write_history(history_path);
        if (error)
        {
            fprintf(stderr, "s3: history: %s\n", strerror(error));
        }
        free(history_path);
        history_path = NULL;
    }
    clear_history();
    clear_completions();
}

// print the commands remembered by readline
int input_show_history(void)
{
    HIST_ENTRY **entries = history_list();
    if (entries != NULL)
    {
        for (int i = 0; entries[i] != NULL; i++)
        {
            printf("%5d  %s\n", history_base + i, entries[i]->line);
        }
    }
    return 0;
}

// save nonempty commands without repeating the previous entry
static void remember_line(const char *line)
{
    const char *nonspace = line;
    while (isspace((unsigned char)*nonspace))
    {
        nonspace++;
    }
    if (*nonspace == '\0')
    {
        return;
    }
    HIST_ENTRY *last = NULL;
    if (history_length > 0)
    {
        last = history_get(history_base + history_length - 1);
    }
    if (last == NULL || strcmp(last->line, line) != 0)
    {
        add_history(line);
    }
}

// read one line from the terminal or from redirected input
int read_command_line(char line[])
{
    if (shell_state.interactive)
    {
        shell_state.interrupted = 0;
        jobs_notify();
        char directory[PATH_MAX];
        char prompt[MAX_PROMPT_LEN];
        if (getcwd(directory, sizeof(directory)) == NULL)
        {
            strcpy(directory, "?");
        }
        snprintf(prompt, sizeof(prompt), "[%.*s s3]$ ", MAX_PROMPT_LEN - 9, directory);
        char *text = readline(prompt);
        if (shell_state.interrupted)
        {
            free(text);
            shell_state.interrupted = 0;
            shell_state.last_status = 128 + SIGINT;
            line[0] = '\0';
            putchar('\n');
            return 1;
        }
        if (text == NULL)
        {
            return 0;
        }
        if (!command_line_fits(text))
        {
            free(text);
            line[0] = '\0';
            return 1;
        }
        strcpy(line, text);
        remember_line(text);
        free(text);
        return 1;
    }

    jobs_reap();
    // fgets returns null if input ends or reading fails
    while (fgets(line, MAX_LINE, stdin) == NULL)
    {
        // a signal may interrupt the read so clear the error and try again
        if (ferror(stdin) && errno == EINTR)
        {
            clearerr(stdin);
            jobs_reap();
            continue;
        }
        if (ferror(stdin))
        {
            perror("s3: input");
        }
        return 0;
    }
    size_t length = strlen(line);
    if (length && line[length - 1] == '\n')
    {
        line[length - 1] = '\0';
    }
    else
    {
        int next = getchar();
        if (next != '\n' && next != EOF)
        {
            // discard the rest so it cannot become another command
            while (next != '\n' && next != EOF)
            {
                next = getchar();
            }
            fprintf(stderr, "s3: command line too long\n");
            line[0] = '\0';
        }
    }
    return 1;
}
