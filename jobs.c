#define _POSIX_C_SOURCE 200809L
#include "s3.h"
#include "jobs.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static struct job *job_list;
static int next_id = 1;

// remember that ctrl c was pressed and handle it outside the signal handler
static void interrupt_handler(int number)
{
    (void)number;
    shell_state.interrupted = 1;
}

// remember that a child changed state so normal code can check it
static void child_handler(int number)
{
    (void)number;
    shell_state.children_changed = 1;
}

// choose what happens when this process receives a signal
static int set_handler(int number, void (*handler)(int), int flags)
{
    struct sigaction action = {0};
    action.sa_handler = handler;
    action.sa_flags = flags;
    sigemptyset(&action.sa_mask);
    if (sigaction(number, &action, NULL) == -1)
    {
        perror("s3: sigaction");
        return 0;
    }
    return 1;
}

// let this process group receive keyboard input and terminal signals
int jobs_give_terminal(pid_t pgid)
{
    if (!shell_state.interactive)
    {
        return 1;
    }
    int result;
    do
    {
        result = tcsetpgrp(shell_state.terminal_fd, pgid);
    } while (result == -1 && errno == EINTR);
    if (result == -1)
    {
        perror("s3: tcsetpgrp");
        return 0;
    }
    return 1;
}

// set up signals and make sure the shell owns the terminal
int jobs_init(void)
{
    shell_state.pgid = getpgrp();
    if (!set_handler(SIGCHLD, child_handler, 0))
    {
        return 0;
    }
    if (!shell_state.interactive)
    {
        return 1;
    }

    // keep a separate terminal handle so redirects do not affect job control
    shell_state.terminal_fd = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3);
    if (shell_state.terminal_fd == -1)
    {
        perror("s3: duplicate terminal");
        return 0;
    }

    // wait until the parent shell lets us use the terminal
    pid_t foreground;
    while ((foreground = tcgetpgrp(shell_state.terminal_fd)) != getpgrp())
    {
        if (foreground == -1)
        {
            perror("s3: tcgetpgrp");
            return 0;
        }
        if (kill(-getpgrp(), SIGTTIN) == -1)
        {
            return 0;
        }
    }
    if (!set_handler(SIGINT, interrupt_handler, 0) || !set_handler(SIGQUIT, SIG_IGN, 0) ||
        !set_handler(SIGTSTP, SIG_IGN, 0) || !set_handler(SIGTTIN, SIG_IGN, 0) ||
        !set_handler(SIGTTOU, SIG_IGN, 0))
    {
        return 0;
    }

    pid_t own_pid = getpid();
    if (getpgrp() != own_pid && setpgid(0, own_pid) == -1)
    {
        perror("s3: setpgid");
        return 0;
    }
    shell_state.pgid = getpgrp();
    if (!jobs_give_terminal(shell_state.pgid))
    {
        return 0;
    }
    if (tcgetattr(shell_state.terminal_fd, &shell_state.terminal_modes) == -1)
    {
        perror("s3: tcgetattr");
        return 0;
    }
    return 1;
}

// let child programs react to terminal signals normally
void jobs_restore_child_signals(void)
{
    // the shell ignores some signals but child programs must receive them
    const int signals[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, SIGCHLD, SIGCONT};
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
    {
        set_handler(signals[i], SIG_DFL, SA_RESTART);
    }
}

// a job is finished once all its processes have finished
int jobs_completed(const struct job *job)
{
    for (size_t i = 0; i < job->count; i++)
    {
        if (!job->processes[i].completed)
        {
            return 0;
        }
    }
    return 1;
}

// a job is stopped when all its remaining processes are stopped
int jobs_stopped(const struct job *job)
{
    int live = 0;
    for (size_t i = 0; i < job->count; i++)
    {
        if (!job->processes[i].completed)
        {
            live = 1;
            if (!job->processes[i].stopped)
            {
                return 0;
            }
        }
    }
    return live;
}

// remember the processes that belong to this job
struct job *jobs_add(pid_t pgid, const pid_t *pids, size_t count, const char *text, int background)
{
    struct job *job = calloc(1, sizeof(*job));
    if (job == NULL)
    {
        return NULL;
    }
    job->processes = calloc(count, sizeof(*job->processes));
    job->text = strdup(text);
    if (job->processes == NULL || job->text == NULL)
    {
        free(job->processes);
        free(job->text);
        free(job);
        return NULL;
    }
    job->pgid = pgid;
    job->count = count;
    job->background = background;
    if (background)
    {
        job->id = next_id++;
    }
    for (size_t i = 0; i < count; i++)
    {
        job->processes[i].pid = pids[i];
    }
    // add the new job at the end of the list
    if (job_list == NULL)
    {
        job_list = job;
    }
    else
    {
        struct job *last_job = job_list;
        while (last_job->next != NULL)
        {
            last_job = last_job->next;
        }
        last_job->next = job;
    }
    return job;
}

// remove one job from the list and release its memory
void jobs_remove(struct job *job)
{
    struct job *previous = NULL;
    struct job *current = job_list;

    // keep the previous job so we can reconnect the list when removing this one
    while (current != NULL && current != job)
    {
        previous = current;
        current = current->next;
    }
    if (current == NULL)
    {
        return;
    }

    if (previous == NULL)
    {
        job_list = job->next;
    }
    else
    {
        previous->next = job->next;
    }
    free(job->text);
    free(job->processes);
    free(job);
}

// forget the parent job list in a child without stopping those jobs
void jobs_detach_after_fork(void)
{
    while (job_list != NULL)
    {
        jobs_remove(job_list);
    }
    next_id = 1;
}

// find the child and save whether it stopped continued or finished
static void record_status(pid_t pid, int status)
{
    for (struct job *job = job_list; job != NULL; job = job->next)
    {
        for (size_t i = 0; i < job->count; i++)
        {
            struct job_process *process = &job->processes[i];
            if (process->pid != pid)
            {
                continue;
            }
            process->status = status;
            if (WIFSTOPPED(status))
            {
                process->stopped = 1;
                job->notified = 0;
            }
            else if (WIFCONTINUED(status))
            {
                process->stopped = 0;
            }
            else
            {
                process->completed = 1;
                process->stopped = 0;
            }
            return;
        }
    }
}

// collect child status changes without waiting for running children
void jobs_reap(void)
{
    int status;
    pid_t pid;
    // a negative one means check any child and wnohang means do not block
    shell_state.children_changed = 0;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0)
    {
        record_status(pid, status);
    }
}

// choose the text shown next to a job
static const char *job_state(const struct job *job)
{
    if (jobs_completed(job))
    {
        return "Done";
    }
    if (jobs_stopped(job))
    {
        return "Stopped";
    }
    return "Running";
}

// show completed or stopped background jobs before the next prompt
void jobs_notify(void)
{
    jobs_reap();
    struct job *job = job_list;
    while (job != NULL)
    {
        // save the next job before this one might be removed
        struct job *next_job = job->next;
        if (job->background && !job->notified && (jobs_completed(job) || jobs_stopped(job)))
        {
            if (shell_state.interactive)
            {
                fprintf(stderr, "[%d] %s\t%s\n", job->id, job_state(job), job->text);
            }
            job->notified = 1;
            if (jobs_completed(job))
            {
                jobs_remove(job);
            }
        }
        job = next_job;
    }
}

// turn the wait status into the exit code returned by the shell
static int exit_status(int status)
{
    if (WIFEXITED(status))
    {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status))
    {
        return 128 + WTERMSIG(status);
    }
    if (WIFSTOPPED(status))
    {
        return 128 + WSTOPSIG(status);
    }
    return 1;
}

// wait for a job and return terminal control to the shell afterwards
int jobs_wait(struct job *job, int foreground, int resume)
{
    if (foreground && !jobs_give_terminal(job->pgid))
    {
        return 1;
    }
    if (resume)
    {
        if (foreground && shell_state.interactive && job->has_terminal_modes)
        {
            tcsetattr(shell_state.terminal_fd, TCSADRAIN, &job->terminal_modes);
        }
        for (size_t i = 0; i < job->count; i++)
        {
            job->processes[i].stopped = 0;
        }
        if (kill(-job->pgid, SIGCONT) == -1)
        {
            perror("s3: continue job");
            if (foreground)
            {
                jobs_give_terminal(shell_state.pgid);
            }
            return 1;
        }
    }
    job->background = 0;
    while (!jobs_completed(job) && !jobs_stopped(job))
    {
        int status;
        // the parent shell tracks group stops; a resumed subshell must keep waiting
        int options = shell_state.subshell ? 0 : WUNTRACED | WCONTINUED;
        pid_t pid = waitpid(-1, &status, options);
        if (pid > 0)
        {
            record_status(pid, status);
        }
        else if (pid == -1 && errno != EINTR)
        {
            if (errno != ECHILD)
            {
                perror("s3: waitpid");
            }
            break;
        }
    }
    // give keyboard input back to the shell after the job finishes or stops
    if (foreground && shell_state.interactive)
    {
        if (jobs_stopped(job) && tcgetattr(shell_state.terminal_fd, &job->terminal_modes) == 0)
        {
            job->has_terminal_modes = 1;
        }
        jobs_give_terminal(shell_state.pgid);
        tcsetattr(shell_state.terminal_fd, TCSADRAIN, &shell_state.terminal_modes);
    }
    if (jobs_stopped(job))
    {
        if (!job->id)
        {
            job->id = next_id++;
        }
        job->background = 1;
        job->notified = 1;
        if (shell_state.interactive)
        {
            fprintf(stderr, "[%d] Stopped\t%s\n", job->id, job->text);
        }
        for (size_t i = 0; i < job->count; i++)
        {
            if (job->processes[i].stopped)
            {
                return exit_status(job->processes[i].status);
            }
        }
    }
    int result = exit_status(job->processes[job->count - 1].status);
    if (result == 128 + SIGINT)
    {
        shell_state.interrupted = 1;
    }
    return result;
}

// find the requested job or use the most recent active job
static struct job *find_job(const char *job_argument, int include_completed)
{
    jobs_reap();
    if (job_argument == NULL || strcmp(job_argument, "%+") == 0 || strcmp(job_argument, "%%") == 0)
    {
        struct job *selected_job = NULL;
        for (struct job *job = job_list; job != NULL; job = job->next)
        {
            if (include_completed || !jobs_completed(job))
            {
                selected_job = job;
            }
        }
        return selected_job;
    }
    // job ids can be written with a percent sign at the start
    if (*job_argument == '%')
    {
        job_argument++;
    }
    if (*job_argument == '\0')
    {
        return NULL;
    }
    char *end;
    errno = 0;
    long id = strtol(job_argument, &end, 10);
    if (errno || *end || id <= 0)
    {
        return NULL;
    }
    for (struct job *job = job_list; job != NULL; job = job->next)
    {
        if (job->id == id && (include_completed || !jobs_completed(job)))
        {
            return job;
        }
    }
    return NULL;
}

// print the jobs still being tracked
int jobs_list(void)
{
    jobs_reap();
    for (struct job *job = job_list; job != NULL; job = job->next)
    {
        if (job->id)
        {
            printf("[%d] %s\t%s\n", job->id, job_state(job), job->text);
        }
    }
    return 0;
}

// bring a job back to the terminal and wait for it
int jobs_foreground(const char *job_argument)
{
    if (shell_state.subshell)
    {
        fprintf(stderr, "fg: unavailable in a subshell\n");
        return 1;
    }
    struct job *job = find_job(job_argument, 0);
    if (job == NULL)
    {
        fprintf(stderr, "fg: no such job\n");
        return 1;
    }
    if (shell_state.interactive)
    {
        printf("%s\n", job->text);
    }
    fflush(stdout);
    int result = jobs_wait(job, 1, jobs_stopped(job));
    if (jobs_completed(job))
    {
        jobs_remove(job);
    }
    return result;
}

// resume a stopped job without giving it the terminal
int jobs_background(const char *job_argument)
{
    if (shell_state.subshell)
    {
        fprintf(stderr, "bg: unavailable in a subshell\n");
        return 1;
    }
    struct job *job = find_job(job_argument, 0);
    if (job == NULL)
    {
        fprintf(stderr, "bg: no such job\n");
        return 1;
    }
    if (!jobs_stopped(job))
    {
        fprintf(stderr, "bg: job is already running\n");
        return 1;
    }
    if (kill(-job->pgid, SIGCONT) == -1)
    {
        perror("bg");
        return 1;
    }
    for (size_t i = 0; i < job->count; i++)
    {
        job->processes[i].stopped = 0;
    }
    job->background = 1;
    job->notified = 0;
    printf("[%d] %s &\n", job->id, job->text);
    return 0;
}

// wait for a chosen job or all background jobs
int jobs_wait_builtin(const char *job_argument)
{
    if (shell_state.subshell)
    {
        fprintf(stderr, "wait: unavailable in a subshell\n");
        return 1;
    }
    if (job_argument != NULL)
    {
        struct job *job = find_job(job_argument, 1);
        if (job == NULL)
        {
            fprintf(stderr, "wait: no such job\n");
            return 127;
        }
        int result = jobs_wait(job, 0, 0);
        if (jobs_completed(job))
        {
            jobs_remove(job);
        }
        return result;
    }
    struct job *job = job_list;
    while (job != NULL)
    {
        struct job *next_job = job->next;
        jobs_wait(job, 0, 0);
        if (jobs_completed(job))
        {
            jobs_remove(job);
        }
        job = next_job;
    }
    return 0;
}

// send a signal to our job without signalling the shell or its caller
static void signal_job(const struct job *job, int number)
{
    if (job->pgid > 0 && job->pgid != getpgrp())
    {
        kill(-job->pgid, number);
    }
    else
    {
        for (size_t i = 0; i < job->count; i++)
        {
            if (!job->processes[i].completed)
            {
                kill(job->processes[i].pid, number);
            }
        }
    }
}

// stop and collect any jobs that remain when the shell exits
void jobs_shutdown(void)
{
    jobs_reap();
    for (struct job *job = job_list; job != NULL; job = job->next)
    {
        if (!jobs_completed(job))
        {
            signal_job(job, SIGHUP);
            signal_job(job, SIGCONT);
        }
    }
    // give jobs a short chance to exit before forcing any remaining ones to stop
    struct timespec pause = {0};
    pause.tv_nsec = 20000000;
    for (int i = 0; i < 5 && job_list; i++)
    {
        jobs_reap();
        int live = 0;
        for (struct job *job = job_list; job != NULL; job = job->next)
        {
            if (!jobs_completed(job))
            {
                live = 1;
            }
        }
        if (!live)
        {
            break;
        }
        nanosleep(&pause, NULL);
    }
    for (struct job *job = job_list; job != NULL; job = job->next)
    {
        if (!jobs_completed(job))
        {
            signal_job(job, SIGKILL);
        }
    }
    for (struct job *job = job_list; job != NULL; job = job->next)
    {
        for (size_t i = 0; i < job->count; i++)
        {
            if (job->processes[i].completed)
            {
                continue;
            }
            while (waitpid(job->processes[i].pid, NULL, 0) == -1 && errno == EINTR)
            {
            }
        }
    }
    while (job_list != NULL)
    {
        jobs_remove(job_list);
    }
}
