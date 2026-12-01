// The cd built-in: cd, cd <dir>, cd -, cd ~, and tracking the previous directory (lwd).
#include "s3.h"

void init_lwd(char lwd[]){
    if (getcwd(lwd, MAX_PATH_LEN) == NULL){ //writes getcwd to lwd
        perror("getcwd failed");
    }
}

void run_cd(char *args[], int argsc, char lwd[]){
    if (argsc > 2){ // cd only takes one directory
        fprintf(stderr, "cd: too many arguments\n");
        return;
    }

    // Save current directory
    char temp[MAX_PATH_LEN];
    int have_cwd = (getcwd(temp, sizeof(temp)) != NULL); //copy cwd into temp and record whether its succesful

    int rc;
    // Situation 1: cd (change to home directory)
    if ((argsc == 1) && (args[1] == NULL)){
        char *home = getenv("HOME");
        if (home == NULL){
            fprintf(stderr, "cd: HOME not set\n");
            return;
        }
        rc = chdir(home);
    } else if ((argsc == 2) && strcmp(args[1], "-") == 0){
        // Situation 2: cd - (go back to previous lwd)
        rc = chdir(lwd);
    } else if ((args[1][0] == '~') && ((args[1][1] == '\0') || (args[1][1] == '/'))){
        // Situation 3: cd ~ or cd ~/folder (replace the leading ~ with $HOME)
        char *home = getenv("HOME");
        if (home == NULL){
            fprintf(stderr, "cd: HOME not set\n");
            return;
        }
        char expanded[MAX_PATH_LEN];
        int n = snprintf(expanded, sizeof(expanded), "%s%s", home, &args[1][1]);
        if ((n < 0) || ((size_t)n >= sizeof(expanded))){
            fprintf(stderr, "cd: path too long\n");
            return;
        }
        rc = chdir(expanded);
    } else {
        // Situation 4 & 5: cd .. or cd <folder>
        rc = chdir(args[1]);
    }

    // Only update lwd if chdir succeeded (returned 0)
    if (rc == 0) {
        if (have_cwd) {
            strcpy(lwd, temp);
        }
    } else {
        perror("cd failed");
    }
}
