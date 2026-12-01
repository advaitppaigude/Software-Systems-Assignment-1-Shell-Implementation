// Command history: a ring buffer of the last MAX_HISTORY commands, navigated with Up/Down.
#include "s3.h"

static char history[MAX_HISTORY][MAX_LINE];
static int history_start = 0;
static int history_count = 0;

// handles up/down arrow ANSI escape sequences to navigate command history
void handle_history_arrows(char line[], int *len, int *hist_idx, const char shell_prompt[]){
    /*
    input routed through this so shell can handle child status changes
    while waiting for input
    */
    int d = read_shell_char();
    if (d == 'O'){ // some terminals send Home/End as ESC O H / ESC O F: read and ignore the last character
        read_shell_char();
    }else if (d == '['){
        int e = read_shell_char();
        // longer sequences have digits/';' before their final character, e.g. Delete = ESC [ 3 ~
        // read them all so the final character (like '~') is not typed into the line
        while ((e >= '0' && e <= '9') || (e == ';')){
            e = read_shell_char();
        }
        if ((e == 'A') && (*hist_idx > 0)){ // up arrow go to previous command
            (*hist_idx)--;
            int phys_idx = (history_start + *hist_idx) % MAX_HISTORY;
            strcpy(line, history[phys_idx]);
            *len = strlen(line);
            printf("\r\033[K%s%s", shell_prompt, line); //output command
        }else if ((e == 'B') && (*hist_idx < history_count)){ // down arrow go to next command
            (*hist_idx)++;
            if (*hist_idx == history_count){ // no next commands just output empty string
                line[0] = '\0';
                *len = 0;
            }else{
                int phys_idx = (history_start + *hist_idx) % MAX_HISTORY;
                strcpy(line, history[phys_idx]);
                *len = strlen(line);
            }
            printf("\r\033[K%s%s", shell_prompt, line); // output command
        }
    }
}

void add_to_history(char line[]){
    int i = 0; //getting rid of leading spaces
    while (line[i] == ' ') {
        i++;
    }
    // check if the first non-space character is not \0
    if (line[i] != '\0'){
        int slot = (history_start + history_count) % MAX_HISTORY;
        snprintf(history[slot], MAX_LINE, "%s", &line[i]);
        if (history_count < MAX_HISTORY){
            history_count++;
        }else{
            history_start = (history_start + 1) % MAX_HISTORY;
        }
    }
}

// number of commands currently stored, so the line editor knows where "past the newest" is
int history_size(void){
    return history_count;
}
