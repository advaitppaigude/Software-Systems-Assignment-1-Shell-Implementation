#ifndef _S3_H_
#define _S3_H_

//See reference for what these libraries provide
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <glob.h>
#include <termios.h>
#include <dirent.h> 


//Constants for array sizes, defined for clarity and code readability
#define MAX_LINE 1024
#define MAX_ARGS 128
// one character per stage plus a pipe between stages
#define MAX_PIPE_STAGES (MAX_LINE / 2)
#define MAX_PATH_LEN 512
#define MAX_PROMPT_LEN 1024
#define MAX_HISTORY 100

//Tab completion limits
#define MAX_TAB_MATCHES 1024        // most command matches collected from $PATH
#define TAB_LIST_CONFIRM_LIMIT 100  // ask "Display all N possibilities?" above this many matches

//Key codes read in raw terminal mode
#define KEY_CTRL_C 3
#define KEY_CTRL_D 4
#define KEY_ESCAPE 27       // start of arrow / Delete / Home key sequences
#define KEY_BACKSPACE 127

//Enum for readable argument indices (use where required)
enum ArgIndex
{
    ARG_PROGNAME,
    ARG_1,
    ARG_2,
    ARG_3,
};

// enum to represent redirection type
typedef enum RedirectType {
    REDIR_NONE,
    REDIR_INPUT,
    REDIR_OUTPUT,
    REDIR_APPEND
} RedirectType;


typedef struct {
    char *input_file;
    char *output_file;
    RedirectType output_type;
} Redirection;



// ===========================================================================
// Shared functions, grouped by the file that defines them
// (helpers used only inside one file stay static in that file)
// ===========================================================================

// ---- prompt.c: custom prompt ----
void construct_shell_prompt(char shell_prompt[], char lwd[]);

// ---- input.c: reading a command line in raw terminal mode ----
void read_command_line(char line[], char lwd[]);
// next input character; also collects finished background jobs while waiting
int read_shell_char(void);

// ---- history.c: command history (Up/Down arrows) ----
void add_to_history(char line[]);
void handle_history_arrows(char line[], int *len, int *hist_idx, const char shell_prompt[]);
int history_size(void);

// ---- tab_completion.c: Tab completion for commands, files and directories ----
void handle_tab_completion(char line[], int *len, const char shell_prompt[], int second_tab);

// ---- parser.c: splitting and tokenizing ----
// splits the command list on top-level ';' and '&', recording which commands run in the background
int parse_command_list(char line[], char *commands[], int background[], int *count);
// splits one command on top-level '|' into pipeline stages
int parse_pipe_stages(char line[], char *pipe_stages[MAX_PIPE_STAGES + 1], int *num_stages);
// tokenizes one stage into args, recording which tokens are real (unquoted) redirection operators
int parse_command(char line[], char *args[], int *argsc, RedirectType operators[]);

// ---- globbing.c: wildcard expansion ----
// expands unquoted * and ? patterns; tokens with quoted[i] set are left literal
int expand_globs(char *args[], int *argsc, const int quoted[], RedirectType operators[]);

// ---- redirection.c: <, > and >> ----
int parse_redirection(char *args[], int *argsc, const RedirectType operators[], Redirection *redir);
int apply_redirection(const Redirection *redir);

// ---- subshell.c: ( ... ) ----
// returns 1 if line is a subshell (args set up to run a new s3), 0 if not, -1 on a syntax error
int prepare_subshell_command(char line[], char shell_path[], char *args[], Redirection *redir);

// ---- cd.c: the cd built-in ----
// initializes lwd with the starting current working directory (using getcwd)
void init_lwd(char lwd[]);
// runs cd in the shell process and updates lwd for cd -
void run_cd(char *args[], int argsc, char lwd[]);

// ---- jobs.c: job control and running commands ----
void init_job_control(int top_level);
void execute_job(char *stages[], int num_stages, int background, const char *command,
                 char shell_path[], char lwd[]);
void reap_background_jobs(void);
const sigset_t *job_input_mask(void);

#endif
