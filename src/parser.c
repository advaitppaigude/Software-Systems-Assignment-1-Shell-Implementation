// Parsing: splitting a line into commands (; and &) and pipeline stages (|), and tokenizing a command.
#include "s3.h"

//Tokenizes line into token_buf (splitting whitespace and unquoted <, >, >> while preserving quoted text)
int parse_command(char line[], char *args[], int *argsc, RedirectType operators[]){
    static char token_buf[MAX_LINE * 2];
    int quoted[MAX_ARGS]; // quoted[k] = 1 if token k contained quotes (so it must not be glob-expanded)
    size_t buf_pos = 0;
    int i = 0;
    *argsc = 0;

    while (line[i] != '\0' && *argsc < MAX_ARGS - 1 && buf_pos < sizeof(token_buf) - 1){ //split and identify all Operation in input
        while (line[i] == ' ' || line[i] == '\t'){ // skip leading whitespace
            i++;
        }
        if (line[i] == '\0'){
            break;
        }
        int token = *argsc;
        quoted[token] = 0;
        // start as a normal word and only mark operators seen outside quotes
        operators[token] = REDIR_NONE;
        args[token] = &token_buf[buf_pos];
        (*argsc)++;
        if (line[i] == '<' || line[i] == '>'){ //check for redirection also handles multiple directions
            operators[token] = line[i] == '<' ? REDIR_INPUT : REDIR_OUTPUT;
            token_buf[buf_pos] = line[i];
            buf_pos++;
            i++;
            if (line[i - 1] == '>' && line[i] == '>' && buf_pos < sizeof(token_buf) - 1){// check for >>
                operators[token] = REDIR_APPEND;
                token_buf[buf_pos] = line[i];
                buf_pos++;
                i++;
            }
        }else{ //tokenise normal input whilst also handling quotes
            int in_single = 0;
            int in_double = 0;
            while ((line[i] != '\0') && (buf_pos < (sizeof(token_buf) - 1))){
                if (line[i] == '\'' && !in_double){
                    in_single = !in_single;
                    quoted[token] = 1;
                    i++;
                }else if (line[i] == '"' && !in_single){
                    in_double = !in_double;
                    quoted[token] = 1;
                    i++;
                }else if (!in_single && !in_double && ((line[i] == ' ') || (line[i] == '\t') || (line[i] == '<') || (line[i] == '>'))){
                    break;
                }else{
                    token_buf[buf_pos] = line[i];
                    buf_pos++;
                    i++;
                }
            }
            // reached the end of the line with a quote still open, e.g. echo "hello
            if (in_single || in_double){
                fprintf(stderr, "s3: unterminated %s quote\n", in_single ? "single" : "double");
                return -1;
            }
        }
        token_buf[buf_pos] = '\0';
        buf_pos++;
    }

    // reject leftover tokens so a late redirection or argument cant get dropped
    size_t trailing_space = strspn(&line[i], " \t");
    if (line[i + trailing_space] != '\0') {
        fprintf(stderr, "s3: too many arguments\n");
        return -1;
    }

    args[*argsc] = NULL; //args must be null terminated
    // expansion can also run out of room, e.g. * matching hundreds of files
    if (expand_globs(args, argsc, quoted, operators) < 0){
        return -1;
    }
    return 0;
}

// A command list also splits on '&', which marks the preceding command as asynchronous.
static int split_top_level(char line[], char delim, char *parts[], int capacity,
                           int background[], int *count){
    int shell_depth = 0;
    int in_single = 0;
    int in_double = 0;

    *count = 0;
    parts[*count] = line;
    (*count)++;

    for (int i = 0; line[i] != '\0'; i++) {
        if (line[i] == '\'' && !in_double) { // toggle ' quote flag outside " quotes
            in_single = !in_single;
        } else if (line[i] == '"' && !in_single) { // toggle " quote flag outside ' quotes
            in_double = !in_double;
        } else if (!in_single && !in_double) {
            if (line[i] == '(') { // count levels of parentheses
                shell_depth++;
            } else if (line[i] == ')' && shell_depth > 0) {
                shell_depth--;
            } else if (shell_depth == 0 && (line[i] == delim || (background && line[i] == '&'))) {
                /*
                delimiter can only split the line when both quote flags are off
                and shell depth is 0
                (outside quotes and brackets)
                */
                if (line[i] == '&' && line[i + 1] == '&') {
                    fprintf(stderr, "s3: '&&' is unsupported\n");
                    return -1;
                }
                // '&' touching a redirection (2>&1, >&, &>) is fd duplication, not "run in background"
                if (line[i] == '&' && ((i > 0 && (line[i - 1] == '>' || line[i - 1] == '<')) || line[i + 1] == '>')) {
                    fprintf(stderr, "s3: redirections like '2>&1', '>&' and '&>' are unsupported\n");
                    return -1;
                }
                if (*count >= capacity - 1) { // save one slot for the closing NULL
                    fprintf(stderr, "s3: too many commands or pipeline stages\n");
                    return -1;
                }
                if (background) {
                    background[*count - 1] = line[i] == '&';
                }
                line[i] = '\0';
                parts[*count] = &line[i + 1];
                (*count)++;
            }
        }
    }
    // a '(' that was never closed would have silently stopped all later splitting
    if (shell_depth > 0) {
        fprintf(stderr, "s3: syntax error: unclosed '('\n");
        return -1;
    }
    parts[*count] = NULL;
    if (background) {
        background[*count - 1] = 0;
    }
    return 0;
}

/*
wrapper for split_top_level()
passes ; as the delimiter and supplies background array which also enables
splitting on & and marks the preceding command as a background job

parse_pipe_stages() also uses the same helper with | and passes NULL for background
because the decision of what runs in foreground or background will apply to the
whole pipeline
*/
int parse_command_list(char line[], char *commands[], int background[], int *count){
    return split_top_level(line, ';', commands, MAX_ARGS, background, count);
}

int parse_pipe_stages(char line[], char *pipe_stages[MAX_PIPE_STAGES + 1], int *num_stages) {
    if (line[strspn(line, " \t")] == '\0') { // check blank command
        *num_stages = 0;
        return 0;
    }
    /*
    pass NULL for background array because earlier command list pass alr
    decided whether the whole pipeline runs in background
    */
    if (split_top_level(line, '|', pipe_stages, MAX_PIPE_STAGES + 1, NULL, num_stages) < 0) {
        return -1;
    }
    // reject leading/trailing/repeated pipes that leave empty commands
    for (int i = 0; i < *num_stages; i++) {
        if (pipe_stages[i][strspn(pipe_stages[i], " \t")] == '\0') {
            fprintf(stderr, "shell: malformed pipeline\n");
            return -1;
        }
    }
    return 0;
}
