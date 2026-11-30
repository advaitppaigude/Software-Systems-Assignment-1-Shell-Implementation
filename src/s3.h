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



//Shell I/O and related functions (add more as appropriate)
void read_command_line(char line[], char lwd[]);
void construct_shell_prompt(char shell_prompt[], char lwd[]);
int parse_command(char line[], char *args[], int *argsc, RedirectType operators[]);

// ===========================================================================
// Srivathsan code
// ===========================================================================

// Initializes lwd with the starting current working directory (using getcwd)
void init_lwd(char lwd[]);

// Executes the 'cd' built-in command and updates lwd
void run_cd(char *args[], int argsc, char lwd[]);

// Splits the command list on top-level ';' and '&', recording background jobs.
int parse_command_list(char line[], char *commands[], int background[], int *count);

// helper function for expanding glob wildcard inputs (* and ?); tokens with quoted[i] set are left literal
void expand_globs(char *args[], int *argsc, const int quoted[], RedirectType operators[]);

// helper functions for history features
void add_to_history(char line[]);
// ===========================================================================
// Advait code 
// ===========================================================================

int parse_redirection(char *args[], int *argsc, const RedirectType operators[], Redirection *redir);
int apply_redirection(const Redirection *redir);

int parse_pipe_stages(char line[], char *pipe_stages[MAX_PIPE_STAGES + 1], int *num_stages);
void init_job_control(int top_level);
void execute_job(char *stages[], int num_stages, int background, const char *command,
                 char shell_path[], char lwd[]);

#endif
