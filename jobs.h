#ifndef S3_JOBS_H
#define S3_JOBS_H

#include <stddef.h>
#include <sys/types.h>
#include <termios.h>

// status of one child process in a job
struct job_process
{
    pid_t pid;
    int status;
    int completed;
    int stopped;
};

// one job can contain several processes when commands are joined by pipes
struct job
{
    // id is shown by jobs and pgid is the process group used for signals
    int id;
    pid_t pgid;
    struct job_process *processes;
    size_t count;
    char *text;
    int background;
    int notified;
    int has_terminal_modes;
    struct termios terminal_modes;
    // points to the next job in the list or null at the end
    struct job *next;
};

int jobs_init(void);
void jobs_restore_child_signals(void);
void jobs_detach_after_fork(void);
int jobs_give_terminal(pid_t pgid);
struct job *jobs_add(pid_t pgid, const pid_t *pids, size_t count, const char *text, int background);
int jobs_completed(const struct job *job);
int jobs_stopped(const struct job *job);
void jobs_remove(struct job *job);
void jobs_reap(void);
void jobs_notify(void);
int jobs_wait(struct job *job, int foreground, int resume);
int jobs_list(void);
int jobs_foreground(const char *job_argument);
int jobs_background(const char *job_argument);
int jobs_wait_builtin(const char *job_argument);
void jobs_shutdown(void);

#endif
