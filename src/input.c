// Reading a command line: raw terminal mode, special keys (Ctrl+C/D, Backspace, Tab, arrows),
// and read_shell_char, which waits for input while still collecting finished background jobs.
#include "s3.h"
#include <errno.h>
#include <sys/select.h>

static struct termios orig_term; // stores terminal attributes used for up/down arrow and tab
static struct termios raw_term;

//Prints a shell prompt and reads input from the user
void read_command_line(char line[], char lwd[]){
    char shell_prompt[MAX_PROMPT_LEN];
    construct_shell_prompt(shell_prompt, lwd); // build shell prompt string
    printf("%s", shell_prompt);

    if (isatty(STDIN_FILENO) == 0){
        size_t len = 0;
        /*
        read chars upto newline, EOF or buffer limit, then add terminator
        if EOF arrives efore any characters, the shell exits
        */
        while (len < MAX_LINE - 1){
            int c = read_shell_char();
            if (c == EOF && len == 0){
                exit(0);
            }
            if (c == EOF || c == '\n'){
                break;
            }
            line[len] = c;
            len++;
        }
        line[len] = '\0';
    }else{ 
        // the user has entered a command 
        tcgetattr(STDIN_FILENO, &orig_term); // store terminal attributes before checking for arrow keys
        /*
        turn off line buffering, echo and keyboard-generated signals
        to let this program directly handle each key itself
        */
        raw_term = orig_term;
        raw_term.c_lflag &= ~(ICANON | ECHO | ISIG);
        tcsetattr(STDIN_FILENO, TCSANOW, &raw_term);
        int len = 0;
        int hist_idx = history_size(); // start just past the newest command
        int last_key_was_tab = 0;
        line[0] = '\0';

        while (1){ // loop until user enters a command
            int second_tab = last_key_was_tab;
            last_key_was_tab = 0;
            int c = read_shell_char();
            if (c == EOF || c == KEY_CTRL_D){ // handle Ctrl+D or EOF
                if (c == EOF || len == 0){
                    tcsetattr(STDIN_FILENO, TCSANOW, &orig_term); // restore previous terminal attributes
                    putchar('\n');
                    exit(0);
                }
            }else if (c == KEY_CTRL_C){ // Ctrl+C while typing: discard the line
                printf("^C\n%s", shell_prompt);
                len = 0;
                line[0] = '\0';
            }else if (c == '\n'){ //user presses enter to start new command
                line[len] = '\0';
                putchar('\n');
                break;
            }else if (c == KEY_BACKSPACE || c == '\b'){ // remove characters when backspace is entered
                if (len > 0){
                    len--;
                    line[len] = '\0';
                    printf("\b \b");
                }
            }else if (c == KEY_ESCAPE){ // arrow, Delete, Home... keys start with ESC
                handle_history_arrows(line, &len, &hist_idx, shell_prompt);
            }else if (c == '\t'){ // tab entered try to complete command
                handle_tab_completion(line, &len, shell_prompt, second_tab);
                last_key_was_tab = 1;
            }else{ // normal ASCII character entered so display it
                if ((c >= 32) && (len < MAX_LINE -1)){ // ignore other control keys (e.g. Ctrl+\, Ctrl+Z)
                    line[len] = c;
                    len++;
                    line[len] = '\0';
                    putchar(c);
                }
            }
        }
        tcsetattr(STDIN_FILENO, TCSANOW, &orig_term); // restore previous terminal attributes
    }
    add_to_history(line); // append current command to history
}

/*
helper that waits for input and also wakes up when a child state changes
this lets shell collect finished background jobs even if you leave the shell
sitting on a prompt
*/
int read_shell_char(void) {
    fflush(stdout);
    for (;;) {
        reap_background_jobs();

        fd_set input;
        FD_ZERO(&input);
        FD_SET(STDIN_FILENO, &input);
        // Unblock SIGCHLD atomically with waiting so an idle prompt can reap jobs.
        if (pselect(STDIN_FILENO + 1, &input, NULL, NULL, NULL, job_input_mask()) > 0) {
            unsigned char c;
            ssize_t n = read(STDIN_FILENO, &c, 1);
            if (n == 1) {
                return c;
            }
            if (n == 0) {
                return EOF;
            }
        }
        if (errno != EINTR) {
            perror("s3: read command");
            if (isatty(STDIN_FILENO)) {
                tcsetattr(STDIN_FILENO, TCSANOW, &orig_term);
            }
            exit(EXIT_FAILURE);
        }
    }
}
