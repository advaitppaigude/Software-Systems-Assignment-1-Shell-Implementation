// Subshells: finding ( ... ) and preparing a new s3 process to run the command inside.
#include "s3.h"

static int find_subshell_bounds(char line[], int *start, int *end){
    int i = (int)strspn(line, " \t"); // skip leading tabs/spaces
    if (line[i] != '('){
        return 0;
    }

    *start = i;
    int depth = 0;
    int in_single = 0;
    int in_double = 0;
    for (; line[i] != '\0'; i++) {
        if (line[i] == '\'' && !in_double) {
            in_single = !in_single;
        } else if (line[i] == '"' && !in_single) {
            in_double = !in_double;
        } else if (!in_single && !in_double && line[i] == '(') {
            depth++;
        } else if (!in_single && !in_double && line[i] == ')') {
            depth--;
            // closing bracket that takes depth back to 0 is one that ends outer subshell
            if (depth == 0) {
                *end = i;
                return 1;
            }
        }
    }
    return 0;
}

// A subshell executes the command between its parentheses in a new s3 process.
int prepare_subshell_command(char line[], char shell_path[], char *args[], Redirection *redir){
    int start, end;
    // set bounds by passing by refernece
    if (!find_subshell_bounds(line, &start, &end)){
        return 0;
    }
    line[end] = '\0';
    char *trailing_args[MAX_ARGS];
    RedirectType operators[MAX_ARGS];
    int trailing_count; // command only valid if trailing_count == 0 after removing redirections
    if (parse_command(&line[end + 1], trailing_args, &trailing_count, operators) < 0){
        return -1;
    }
    if (parse_redirection(trailing_args, &trailing_count, operators, redir) < 0){
        return -1;
    }
    if (trailing_count > 0){
        fprintf(stderr, "s3: unexpected text after subshell\n");
        return -1;
    }
    args[0] = shell_path;
    args[1] = &line[start + 1];
    args[2] = NULL;
    return 1;
}
