// Custom prompt: builds the [user@host:cwd s3]$ prompt (plain [cwd s3]$ for scripts).
#include "s3.h"

void construct_shell_prompt(char shell_prompt[], char lwd[]){
    // get current working directory to display in shell 
    char cwd[MAX_PATH_LEN]; 
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        strcpy(cwd, lwd);
    }
    // check if command is being entered by user or by script
    if (isatty(STDIN_FILENO) == 0){ // if a script is entering the command then keep simple prompt style
        snprintf(shell_prompt, MAX_PROMPT_LEN, "[%s s3]$ ", cwd);
    }else{ // show custom prompt when user is using shell
        char *user = getenv("USER");
        char *home = getenv("HOME");
        char display_cwd[MAX_PATH_LEN + 1]; // +1 for the '~' that can replace HOME

        // an empty HOME would match every path, so only shorten when HOME is set and non-empty
        if ((home != NULL) && (home[0] != '\0')){
            size_t home_len = strlen(home);
            if ((strncmp(cwd, home, home_len) == 0) && ((cwd[home_len] == '/') || (cwd[home_len] == '\0'))){ // find and replace home directory
                // snprintf never writes past display_cwd, even for a very long path
                snprintf(display_cwd, sizeof(display_cwd), "~%s", &cwd[home_len]);
            }else{
                strcpy(display_cwd, cwd);
            }
        }else{
            strcpy(display_cwd, cwd);
        }

        if (user == NULL){ // error handling for adding username
            user = "user";
        }

        char host[64];
        if(gethostname(host, sizeof(host)) < 0){ // error handling for hostname
            strcpy(host, "localhost");
        }
        // format custom prompt into shell_prompt buffer
        snprintf(shell_prompt, MAX_PROMPT_LEN, "\033[0;33m[\033[1;32m%s@%s\033[0m:\033[1;34m%s\033[0;33m s3]$\033[0m ", user, host, display_cwd);
    }
}
