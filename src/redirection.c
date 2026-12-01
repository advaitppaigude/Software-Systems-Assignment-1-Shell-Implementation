// Redirection: parsing <, > and >> out of a command and connecting the files in the child.
#include "s3.h"

static void reset_redirection(Redirection *redir) {
    redir->input_file = NULL;
    redir->output_file = NULL;
    redir->output_type = REDIR_NONE;
}

int parse_redirection(char *args[], int *argsc, const RedirectType operators[], Redirection *redir) {
    reset_redirection(redir);

    int new_argsc = 0;
    for (int i = 0; i < *argsc; i++) {
        // use the saved type because a quoted '>' has already lost its quotes here
        RedirectType operator = operators[i];

        if (operator != REDIR_NONE) {
            if (i + 1 >= *argsc) { // no filename given
                reset_redirection(redir);
                fprintf(stderr, "missing redirection filename \n");
                return -1;
            }
            if (operators[i + 1] != REDIR_NONE) {
                reset_redirection(redir);
                fprintf(stderr, "cannot provide redirection operator as filename \n");
                return -1;
            }
            if (operator == REDIR_INPUT) {
                if (redir->input_file != NULL) {
                    reset_redirection(redir);
                    fprintf(stderr, "multiple redirection tokens \n");
                    return -1;
                }
                redir->input_file = args[i + 1];
            } else {
                if (redir->output_file != NULL) {
                    reset_redirection(redir);
                    fprintf(stderr, "multiple redirection tokens \n");
                    return -1;
                }
                redir->output_file = args[i + 1];
                redir->output_type = operator;
            }
            i++; // skip filename token
        } else {
            args[new_argsc] = args[i];
            new_argsc++;
        }
    }

    *argsc = new_argsc;
    args[*argsc] = NULL;

    return 0;
}

//open file if < or > is found 
int apply_redirection(const Redirection *redir) {
    if (redir == NULL) {
        return 0;
    }

    if (redir->input_file != NULL) {
        int fd = open(redir->input_file, O_RDONLY);
        if (fd < 0) {
            perror("open failed");
            return -1;
        }
        int dup_status = dup2(fd, STDIN_FILENO);
        if (dup_status < 0) {
            perror("redirect failed");
            close(fd);
            return -1;
        }
        close(fd);
    }

    if (redir->output_file != NULL) {
        int flags = O_WRONLY | O_CREAT | ((redir->output_type == REDIR_APPEND) ? O_APPEND : O_TRUNC);
        int fd = open(redir->output_file, flags, 0644);
        if (fd < 0) {
            perror("open failed");
            return -1;
        }
        int dup_status = dup2(fd, STDOUT_FILENO);
        if (dup_status < 0) {
            perror("redirect failed");
            close(fd);
            return -1;
        }
        close(fd);
    }

    return 0;
}
