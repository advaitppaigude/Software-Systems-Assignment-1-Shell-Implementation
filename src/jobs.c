// Job control and command execution: launching commands and pipelines as jobs, the job table,
// foreground/background (&, fg, bg, jobs), terminal hand-over and built-in dispatch.
#include "s3.h"
#include <errno.h>
#include <limits.h>

// Jobs own all the direct children in a pipeline.
typedef struct {
    pid_t pid;
    int stopped;
} JobProcess;

typedef struct Job {
    struct Job *next;
    unsigned int id;
    pid_t pgid;
    int process_count;
    int remaining;
    int stopped;
    int has_terminal_modes;
    struct termios terminal_modes;
    JobProcess processes[MAX_PIPE_STAGES];
    char command[];
} Job;

// Keep the job list in launch order for display by job number.
static Job *jobs;
static Job **jobs_tail = &jobs;
static unsigned int next_job_id = 1;
static int independent_jobs;
static pid_t shell_group;
static int terminal_fd = -1;
static sigset_t input_mask;

// signal mask to use while waiting for input: everything the shell blocks except SIGCHLD,
// so a finished background job wakes the prompt (used by read_shell_char in input.c)
const sigset_t *job_input_mask(void) {
    return &input_mask;
}

static void child_changed(int signo) {
    // wake pselect - the shell updates the job table outside the handler
    (void)signo;
}

// set up how the shell hears about its children and who controls the terminal
void init_job_control(int top_level) {
    sigset_t child_signal;
    sigemptyset(&child_signal);
    sigaddset(&child_signal, SIGCHLD);

    struct sigaction action = {0};
    action.sa_handler = child_changed;
    sigemptyset(&action.sa_mask);
    /*
    sigprocmask blocks SIGCHLD and saves prev mask in input_mask
    sigaction sets child_changed as the SIGCHLD handler
    */
    if (sigprocmask(SIG_BLOCK, &child_signal, &input_mask) < 0 ||
        sigaction(SIGCHLD, &action, NULL) < 0) {
        perror("s3: job control setup");
        exit(EXIT_FAILURE);
    }
    // allow SIGCHLD to wake this during pselect() by removing from wait mask
    sigdelset(&input_mask, SIGCHLD);

    // decide whether this shell is managing its own jobs
    independent_jobs = top_level;
    if (!top_level) {
        // an executing subshell shares process group with enclosing job
        return;
    }

    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    pid_t foreground_group = tcgetpgrp(STDIN_FILENO); // determine who owns terminal
    if (foreground_group < 0) {
        return;
    }

    signal(SIGTTIN, SIG_DFL);
    /*
    getpgrp() gices s3's group
    if it differs from the terminals foreground group,
    s3 sends itself SIGTTIN to pause
    */
    while (foreground_group != getpgrp()) {
        if (kill(getpid(), SIGTTIN) < 0 ||
            (foreground_group = tcgetpgrp(STDIN_FILENO)) < 0) {
            perror("s3: wait for terminal");
            exit(EXIT_FAILURE);
        }
    }
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);

    shell_group = getpid();
    // setpgid puts s3 in its own group if needed (changes which group process belongs to)
    if ((getpgrp() != shell_group && setpgid(0, shell_group) < 0) ||
        /*
        tcsetpgrp tells terminal which group gets the keyboard (which group is treated as foreground)
        
        shell now ignores SIGTTOU so it can take back terminal from job
        without suspending itself
        */
        tcsetpgrp(STDIN_FILENO, shell_group) < 0) {
        perror("s3: take terminal");
        exit(EXIT_FAILURE);
    }
    terminal_fd = STDIN_FILENO;
}

static void record_child_status(pid_t pid, int status) {
    // finding matching process inside job table
    for (Job *job = jobs; job != NULL; job = job->next) {
        for (int i = 0; i < job->process_count; i++) {
            JobProcess *process = &job->processes[i];
            if (process->pid != pid) {
                continue;
            }

            int stopped = WIFSTOPPED(status);
            // stopped is NEW flag, process->stopped is OLD flag
            job->stopped += stopped - process->stopped;
            process->stopped = stopped;
            /*
            if child exited or killed by signal then clear PID slot and
            decrement job->remaining
            because remaining counts all live children including stopped ones

            */
            if (WIFEXITED(status) || WIFSIGNALED(status)) {
                process->pid = 0;
                job->remaining--;
            }
            return;
        }
    }
}

static void discard_finished_jobs(void) {
    Job **link = &jobs;
    while (*link != NULL) {
        Job *job = *link;
        if (job->remaining == 0) { // can remove the job entirely
            *link = job->next;
            free(job);
        } else {
            link = &job->next;
        }
    }
    jobs_tail = link;
}

void reap_background_jobs(void) {
    int status;
    pid_t pid;
    /*
    WNOHANG means the shell can collect any child status changes that
    are already available and returns immediately once there are none left

    WUNTRACED and WCONTINUED also let it pick up children that stopped or resuned

    each event goes to record_child_status so that after the loop,
    discard_finished_jobs() can remove any jobs whose children have all exited
    */
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0) {
        record_child_status(pid, status);
    }
    discard_finished_jobs();
}

static void wait_for_job(Job *job) {
    int options = job->pgid > 0 ? WUNTRACED | WCONTINUED : 0;
    // keep waiting until each child in this job has either stopped or exited
    while (job->remaining > job->stopped) {
        int status;
        pid_t pid = waitpid(-1, &status, options);
        if (pid > 0) {
            record_child_status(pid, status);
        } else if (errno != EINTR) {
            perror("s3: waitpid");
            break;
        }
    }
}


static int continue_job(Job *job) {
    /*
    this function is what actually resumes processes
    negative group id tells OS to send SIGCONT to whole
    process group with one call
    */
    if (kill(-job->pgid, SIGCONT) < 0) {
        return -1;
    }
    // update each child stopped flag in shell records
    for (int i = 0; i < job->process_count; i++) {
        job->processes[i].stopped = 0;
    }
    job->stopped = 0;
    return 0;
}

static void kill_unlaunched_job(Job *job) {
    // the launch pipe still holds the children, so none has started executing
    for (int i = 0; i < job->process_count; i++) {
        kill(job->processes[i].pid, SIGKILL);
    }
}

// runs job with terminal waits, then gives terminal back to shell
static void foreground_job(Job *job, int launch_fd) {
    struct termios shell_modes;
    int saved_modes = 0;

    if (terminal_fd >= 0) {
        // save current settings and then change which group has control
        saved_modes = tcgetattr(terminal_fd, &shell_modes) == 0;
        if (tcsetpgrp(terminal_fd, job->pgid) < 0) {
            perror("s3: give terminal to job");
            if (launch_fd >= 0) {
                kill_unlaunched_job(job);
                close(launch_fd);
                wait_for_job(job);
            }
            reap_background_jobs();
            return;
        }
    }

    if (launch_fd >= 0) { // new job has launch_fd >= 0
        /*
        closing that end of launch pipe gives waiting children EOF
        which releases them
        */
        close(launch_fd);
    } else {
        if (terminal_fd >= 0 && job->has_terminal_modes) {
            tcsetattr(terminal_fd, TCSADRAIN, &job->terminal_modes);
        }
        if (continue_job(job) < 0 && errno != ESRCH) {
            perror("fg: continue job");
        }
    }

    /*
    wait and then take the terminal back
    if the job stopped, it saves job terminal settings
    for the next fg before restoring its own settings
    a stopped job gets an ID if needed and stays in the table
    
    finished job is removdd
    */
    wait_for_job(job);

    if (terminal_fd >= 0) {
        if (tcsetpgrp(terminal_fd, shell_group) < 0) {
            perror("s3: reclaim terminal");
        }
        if (job->remaining > 0) {
            job->has_terminal_modes = tcgetattr(terminal_fd, &job->terminal_modes) == 0;
        }
        if (saved_modes) {
            tcsetattr(terminal_fd, TCSADRAIN, &shell_modes);
        }
    }

    if (job->remaining > 0) {
        if (job->id == 0) {
            job->id = next_job_id;
            next_job_id++;
        }
        printf("[%u] Stopped\n", job->id);
    }
    discard_finished_jobs();
}

// reads shell job table and prints the jobs that are still active
static void list_jobs(void) {
    /*
    refersh table :
    collect pending status changes + remove any finished jobs before printing
    */
    reap_background_jobs();

    const Job *current = NULL;
    const Job *previous = NULL;
    /*
    find the two newest numbered jobs so we can mark them when printing the list
    + marks newest active job (the one that normal fg selects)
    - marks previous active job
    if shown as [2]-, can select with fg %2
    bg looks for newest job with a stopped child, so can pick older job when + alr running

    keep shifting current into previous as each numbered job visited
    */
    for (const Job *job = jobs; job != NULL; job = job->next) {
        if (job->id != 0) {
            previous = current;
            current = job;
        }
    }
    /*
    print each row
    but skip ID 0 which means the job hasnt received visible job num yet
    */
    for (const Job *job = jobs; job != NULL; job = job->next) {
        if (job->id == 0) {
            continue;
        }
        char marker = ' ';
        if (job == current) {
            marker = '+';
        } else if (job == previous) {
            marker = '-';
        }
        int stopped = job->stopped == job->remaining;
        printf("[%u]%c  %-23s %s%s\n", job->id, marker,
               stopped ? "Stopped" : "Running", job->command, stopped ? "" : " &");
    }
    fflush(stdout);
}

// handle jobs, fg and bg using the job table
static void run_job_builtin(char *args[], int argsc) {
    const char *name = args[0];
    if (strcmp(name, "jobs") == 0) {
        if (argsc == 1) {
            list_jobs();
        } else {
            fprintf(stderr, "jobs: usage: jobs\n");
        }
        return;
    }

    int foreground = strcmp(name, "fg") == 0;
    unsigned long id = 0;
    if (argsc == 2) {
        // accept a job number with or without the leading %
        const char *digits = args[1][0] == '%' ? args[1] + 1 : args[1];
        if (digits[0] != '\0' && digits[strspn(digits, "0123456789")] == '\0') {
            id = strtoul(digits, NULL, 10);
        }
    }
    if (argsc > 2 || (argsc == 2 && (id == 0 || id > UINT_MAX))) {
        fprintf(stderr, "%s: usage: %s [%%job-id]\n", name, name);
        return;
    }

    /*
    refresh table before selecting so finished jobs are removed
    when no id given, fg picks newest job and bg picks newest one with a stopped child
    */
    reap_background_jobs();
    Job *selected = NULL;
    for (Job *job = jobs; job != NULL; job = job->next) {
        if (id != 0 && job->id == id) {
            selected = job;
            break;
        }
        if (id == 0 && (foreground || job->stopped > 0) &&
            (selected == NULL || job->id > selected->id)) {
            selected = job;
        }
    }
    if (selected == NULL) {
        fprintf(stderr, "%s: no matching %sjob\n", name, !foreground && id == 0 ? "stopped " : "");
    } else if (foreground) {
        foreground_job(selected, -1);
    } else if (selected->stopped == 0) {
        fprintf(stderr, "bg: job is already running\n");
    } else if (continue_job(selected) < 0) {
        perror("bg: continue job");
    } else {
        printf("[%u] Running\n", selected->id);
    }
}

// return 1 if handled, 0 if caller should try an external command
static int run_builtin(char *args[], int argsc, char lwd[], int in_shell) {
    if (strcmp(args[0], "cd") == 0) {
        run_cd(args, argsc, lwd);
        return 1;
    }
    if (strcmp(args[0], "exit") == 0) {
        if (in_shell) {
            exit(EXIT_SUCCESS);
        }
        _exit(EXIT_SUCCESS);
    }
    if (strcmp(args[0], "fg") != 0 && strcmp(args[0], "bg") != 0 &&
        strcmp(args[0], "jobs") != 0) {
        return 0;
    }
    // main shell owns job table so only it handles fg, bg and jobs
    if (in_shell && independent_jobs) {
        run_job_builtin(args, argsc);
    } else {
        fprintf(stderr, "%s: job control requires the main shell\n", args[0]);
    }
    return 1;
}

/*
set up args and redirection for one stage
subshell uses path to s3 and the command inside parentheses as its two args
*/
static int prepare_stage(char *stage, char shell_path[], char *args[], int *argsc, Redirection *redir) {
    int subshell = prepare_subshell_command(stage, shell_path, args, redir);
    if (subshell == 0) {
        RedirectType operators[MAX_ARGS];
        if (parse_command(stage, args, argsc, operators) < 0) {
            return -1;
        }
        return parse_redirection(args, argsc, operators, redir);
    }
    *argsc = 2;
    return subshell;
}

// join the job group if needed and wait for parent to release this child
static void setup_child(int own_group, pid_t pgid, int launch_pipe[2]) {
    // close the write end in the child so readers get EOF when parent closes its end
    close(launch_pipe[1]);
    if (own_group && setpgid(0, pgid) < 0) {
        perror("s3: set child process group");
        _exit(EXIT_FAILURE);
    }
    // restore default signal handling so terminal signals affect child normally
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    signal(SIGTTIN, SIG_DFL);
    signal(SIGTTOU, SIG_DFL);
    sigprocmask(SIG_SETMASK, &input_mask, NULL);

    // parent releases all stages after job setup and any tty handoff
    char ignored;
    ssize_t n;
    do {
        n = read(launch_pipe[0], &ignored, 1);
    } while (n < 0 && errno == EINTR);
    close(launch_pipe[0]);
    if (n < 0) {
        _exit(EXIT_FAILURE);
    }
}

static void redirect_child_fd(int fd, int target) {
    if (fd == target) {
        return;
    }
    if (dup2(fd, target) < 0) {
        perror("s3: connect child stream");
        _exit(EXIT_FAILURE);
    }
    close(fd);
}

/*
same launch path for one command or multiple pipeline stages
handle a standalone foreground builtin in the current shell before forking
*/
void execute_job(char *stages[], int num_stages, int background, const char *command,
                 char shell_path[], char lwd[]) {
    char *args[MAX_ARGS];
    int argsc;
    Redirection redir;
    if (num_stages == 1) {
        if (prepare_stage(stages[0], shell_path, args, &argsc, &redir) < 0 || argsc == 0) {
            return;
        }
        if (!background && run_builtin(args, argsc, lwd, 1)) {
            return;
        }
    }

    // trim spaces/tabs around the command text saved for jobs
    command += strspn(command, " \t");
    size_t command_length = strlen(command);
    while (command_length > 0 && strchr(" \t", command[command_length - 1]) != NULL) {
        command_length--;
    }
    Job *job = calloc(1, sizeof(*job) + command_length + 1);
    if (job == NULL) {
        perror("s3: allocate job");
        return;
    }
    int launch_pipe[2];
    if (pipe(launch_pipe) < 0) {
        perror("s3: create launch pipe");
        free(job);
        return;
    }
    memcpy(job->command, command, command_length);
    *jobs_tail = job;
    jobs_tail = &job->next;

    int own_group = independent_jobs && (terminal_fd >= 0 || background);
    int prev_read_fd = -1;
    for (int i = 0; i < num_stages; i++) {
        int next_pipe[2] = {-1, -1};
        int is_last = i == num_stages - 1;
        if (!is_last && pipe(next_pipe) < 0) {
            perror("s3: create pipeline");
            break;
        }

        // fork one child for each stage
        pid_t pid = fork();
        if (pid == 0) {
            setup_child(own_group, job->pgid, launch_pipe);
            // connect pipes first so explicit redirection can override them later
            if (prev_read_fd >= 0) {
                redirect_child_fd(prev_read_fd, STDIN_FILENO);
            } else if (background && terminal_fd < 0) {
                int null_fd = open("/dev/null", O_RDONLY);
                if (null_fd < 0) {
                    perror("s3: open /dev/null");
                    _exit(EXIT_FAILURE);
                }
                redirect_child_fd(null_fd, STDIN_FILENO);
            }
            if (!is_last) {
                close(next_pipe[0]);
                redirect_child_fd(next_pipe[1], STDOUT_FILENO);
            }
            if (num_stages > 1 &&
                (prepare_stage(stages[i], shell_path, args, &argsc, &redir) < 0 || argsc == 0)) {
                _exit(EXIT_FAILURE);
            }
            if (apply_redirection(&redir) < 0) {
                _exit(EXIT_FAILURE);
            }
            if (run_builtin(args, argsc, lwd, 0)) {
                _exit(EXIT_SUCCESS);
            }
            execvp(args[0], args);
            perror("execvp");
            _exit(EXIT_FAILURE);
        }

        /*
        close pipe ends the parent no longer needs so readers can see EOF
        keep next read end for the next stage
        */
        if (prev_read_fd >= 0) {
            close(prev_read_fd);
        }
        if (!is_last) {
            close(next_pipe[1]);
        }
        prev_read_fd = next_pipe[0];

        if (pid < 0) {
            perror("s3: fork");
            break;
        }
        job->processes[job->process_count].pid = pid;
        job->process_count++;
        job->remaining++;
        if (own_group) {
            if (job->pgid == 0) {
                job->pgid = pid;
            }
            // parent also sets the group so it is ready before the terminal handoff
            if (setpgid(pid, job->pgid) < 0) {
                perror("s3: set job process group");
                break;
            }
        }
        if (is_last) {
            close(launch_pipe[0]);
            if (background) {
                if (own_group) {
                    job->id = next_job_id;
                    next_job_id++;
                    printf("[%u] %ld\n", job->id, (long)job->pgid);
                    fflush(stdout);
                }
                close(launch_pipe[1]);
            } else {
                foreground_job(job, launch_pipe[1]);
            }
            return;
        }
    }

    if (prev_read_fd >= 0) {
        close(prev_read_fd);
    }
    kill_unlaunched_job(job);
    close(launch_pipe[0]);
    close(launch_pipe[1]);
    wait_for_job(job);
    discard_finished_jobs();
}
