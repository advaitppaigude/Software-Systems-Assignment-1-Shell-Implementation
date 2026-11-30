#include "s3.h"
#include <errno.h>
#include <limits.h>
#include <sys/select.h>

static int read_shell_char(void);
static const char *const builtins[] = {"cd", "exit", "fg", "bg", "jobs"};

static char history[MAX_HISTORY][MAX_LINE];
static int history_start = 0;
static int history_count = 0;
// ===========================================================================
// Srivathsan code 
// ===========================================================================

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
        char display_cwd[MAX_PATH_LEN];

        if (home != NULL){ // error handling for truncating home
            size_t home_len = strlen(home);
            if ((strncmp(cwd, home, home_len) == 0) && ((cwd[home_len] == '/') || (cwd[home_len] == '\0'))){ // find and replace home directory
                strcpy(display_cwd, "~");
                strcat(display_cwd, &cwd[home_len]);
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

static struct termios orig_term; // stores terminal attributes used for up/down arrow and tab
static struct termios raw_term;

// handles up/down arrow ANSI escape sequences to navigate command history
static void handle_history_arrows(char line[], int *len, int *hist_idx, const char shell_prompt[]){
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

//Returns how many leading characters all matches have in common
static size_t common_prefix_len(const char * const matches[], size_t count){
    size_t common = strlen(matches[0]); // the prefix can be at most as long as the first match
    for (size_t i = 1; i < count; i++){
        size_t j = 0;
        while ((j < common) && (matches[i][j] == matches[0][j])){ // stop at the first difference ('\0' also stops it)
            j++;
        }
        common = j; // the shared prefix can only get shorter
    }
    return common;
}

//Fills in the part all matches share; if nothing new can be added, lists the matches and redraws the prompt
static void apply_tab_matches(char line[], int *len, int start, const char shell_prompt[], const char * const matches[], size_t count, int second_tab){
    if (count == 0){
        return;
    }
    size_t typed = (size_t)(*len - start); // characters of the word already typed
    size_t common = common_prefix_len(matches, count);

    if (common > typed){ // matches share more than what is typed: fill it in (covers the single-match case)
        if ((size_t)start + common < (size_t)MAX_LINE){
            memcpy(&line[start], matches[0], common);
            line[start + common] = '\0'; // memcpy does not add the terminator
            *len = start + common;
        }
    }else{ // nothing more to fill in: list all candidates on a new line
        if (second_tab == 0){
            putchar('\a');
            fflush(stdout);
            return;
        }else if (count > TAB_LIST_CONFIRM_LIMIT){ // many matches: ask before printing them all
            printf("\nDisplay all %zu possibilities? (y/n) ", count);
            fflush(stdout); // raw mode: make sure the question shows before waiting for a key
            /*
            input routed through this so shell can handle child status changes
            while waiting for input
            */
            int input = read_shell_char();
            if (input != 'y'){
                printf("\n%s%s", shell_prompt, line);
                return;
            }
        }
        putchar('\n');
        for (size_t i = 0; i < count; i++){
            printf("%s ", matches[i]);
        }
        putchar('\n');
    }
    printf("\r\033[K%s%s", shell_prompt, line);
}

static int cmp_str(const void *a, const void *b){
    return strcmp(*(const char * const *)a, *(const char * const *)b);
}

//helper to find matches from $PATH
static size_t collect_path_commands(const char *prefix, char *matches[], size_t max){
    char* path_env = getenv("PATH");
    if (path_env == NULL){
        return 0;
    }
    char* path_copy = strdup(path_env);
    if (path_copy == NULL){
        return 0;
    }
    size_t count = 0;                    // number of matches stored so far
    size_t prefix_len = strlen(prefix);  // computed once, not for every file
    struct dirent *entry;                // one directory entry returned by readdir
    char *saveptr;
    for (char *dir = strtok_r(path_copy, ":", &saveptr); dir != NULL; dir = strtok_r(NULL, ":", &saveptr)) {
        DIR *d = opendir(dir);
        if (d == NULL){
            continue;
        }
        while ((entry = readdir(d)) != NULL){
            if (count >= max){ // matches[] is full: stop collecting
                break;
            }
            //skip names that don't start with what the user typed
            if (strncmp(entry->d_name, prefix, prefix_len) != 0){
                continue;
            }
            // skip the . and .. entries every directory has
            if ((strcmp(entry->d_name, ".") == 0) || (strcmp(entry->d_name, "..") == 0)){
                continue;
            }
            // build "dir/name" so access() can check the actual file
            char full[MAX_PATH_LEN];
            int n = snprintf(full, sizeof(full), "%s/%s", dir, entry->d_name);
            if ((n < 0) || ((size_t)n >= sizeof(full))){ // path too long to fit: skip it
                continue;
            }
            // only keep files the user is allowed to run
            if (access(full, X_OK) != 0){
                continue;
            }
            // copy the name: entry->d_name is overwritten by the next readdir()
            char *name = strdup(entry->d_name);
            if (name != NULL){
                matches[count] = name;
                count++;
            }
        }
        closedir(d);
    }
    free(path_copy);
    // add matching built-ins too, since s3 implements them internally
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]) && count < max; i++){
        if (strncmp(builtins[i], prefix, prefix_len) == 0){
            // copying name so it can be freed like matches found on path
            char *command = strdup(builtins[i]);
            if (command != NULL){
                matches[count] = command;
                count++;
            }
        }
    }

    //sort matches
    qsort(matches, count, sizeof(char *), cmp_str);

    if (count == 0){
        return 0;
    }
    //remove duplicates these will be sorted right beside each other
    size_t w = 1;
    for (size_t i = 1; i < count; i++){
        if (strcmp(matches[i], matches[w-1]) == 0){
            free(matches[i]);
        }else{
            matches[w] = matches[i];
            w++;
        }
    } 
    return w;
}

//Returns 1 if the word starting at start is the argument of a cd command (e.g. "cd t", "ls ; cd t")
static int is_cd_argument(const char line[], int start){
    int k = start - 1;
    while (k >= 0 && strchr(";|(&", line[k]) == NULL){
        k--;
    }
    k++;
    while (line[k] == ' '){ // skip spaces before the command name
        k++;
    }
    return (strncmp(&line[k], "cd ", 3) == 0) && (k + 3 <= start);
}

//Handles Tab completion for the current word under the cursor
static void handle_tab_completion(char line[], int *len, const char shell_prompt[], int second_tab){
    int start = *len; // start from the back
    while (start > 0 && strchr(" ;|(&", line[start - 1]) == NULL){
        start--;
    }
    if (start < *len){
        //command search 
        int prev = start - 1;
        while (prev >= 0 && line[prev] == ' '){
            prev--;
        }
        if ((prev < 0 || strchr(";|(&", line[prev]) != NULL) && strchr(&line[start], '/') == NULL){
            char *matches[MAX_TAB_MATCHES];
            size_t match_count = collect_path_commands(&line[start], matches, MAX_TAB_MATCHES);
            apply_tab_matches(line, len, start, shell_prompt, (const char * const *)matches, match_count, second_tab);
            for (size_t i = 0; i < match_count; i++){
                free(matches[i]);
            }
        }else{
            // glob to find matching file/folder names for the word typed
            char pattern[MAX_LINE];
            snprintf(pattern, sizeof(pattern), "%s*", &line[start]);
            glob_t tab_results;
            int dirs_only = is_cd_argument(line, start);
            // GLOB_MARK adds a '/' to the end of every directory name, so directories can be picked out after cd
            if (glob(pattern, dirs_only ? GLOB_MARK : 0, NULL, &tab_results) == 0){
                if (dirs_only){
                    // keep only the directories (names ending in '/')
                    const char **dirs = malloc(tab_results.gl_pathc * sizeof(char *));
                    if (dirs != NULL){
                        size_t dir_count = 0;
                        for (size_t i = 0; i < tab_results.gl_pathc; i++){
                            size_t name_len = strlen(tab_results.gl_pathv[i]);
                            if ((name_len > 0) && (tab_results.gl_pathv[i][name_len - 1] == '/')){
                                dirs[dir_count] = tab_results.gl_pathv[i];
                                dir_count++;
                            }
                        }
                        apply_tab_matches(line, len, start, shell_prompt, dirs, dir_count, second_tab);
                        free(dirs);
                    }
                }else{
                    apply_tab_matches(line, len, start, shell_prompt, (const char * const *)tab_results.gl_pathv, tab_results.gl_pathc, second_tab);
                }
                globfree(&tab_results); // release glob
            }
        }
    }
}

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
        int hist_idx = history_count;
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
    expand_globs(args, argsc, quoted, operators);
    return 0;
}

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
static int prepare_subshell_command(char line[], char shell_path[], char *args[], Redirection *redir){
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

void expand_globs(char *args[], int *argsc, const int quoted[], RedirectType operators[]){
    static char *glob_allocs[MAX_ARGS];
    static int glob_alloc_count = 0;
    for (int i = 0; i < glob_alloc_count; i++) {
        free(glob_allocs[i]);
    }
    glob_alloc_count = 0;

    // create new copy of args and argsc to store glob outputs
    char *new_args[MAX_ARGS];
    // keep operator types lined up with args when a pattern expands to multiple words
    RedirectType new_operators[MAX_ARGS];
    int new_argsc = 0;
    for (int i = 0; ((i < *argsc) && (new_argsc < MAX_ARGS - 1)); i++){ // loop through each token
        glob_t results;
        if (!quoted[i] && (strchr(args[i], '*') != NULL || strchr(args[i], '?') != NULL)){ // unquoted token containing * or ?
            if (glob(args[i], GLOB_NOCHECK, NULL, &results) == 0){ // use glob() function
                for (size_t j = 0; j < results.gl_pathc && new_argsc < MAX_ARGS - 1; j++){
                    char *dup = strdup(results.gl_pathv[j]);
                    if (dup != NULL) {
                        glob_allocs[glob_alloc_count] = dup;
                        glob_alloc_count++;
                        new_args[new_argsc] = dup; // append args with glob results
                        // a glob result stays a word even if its name is >
                        new_operators[new_argsc] = REDIR_NONE;
                        new_argsc++;
                    }
                }
                globfree(&results);
            }
        }else{
            new_args[new_argsc] = args[i]; // quoted or no wildcard: keep the token literally
            new_operators[new_argsc] = operators[i];
            new_argsc++;
        }
    }

    //update args and argsc 
    for (int i = 0; i < new_argsc; i++) { 
        args[i] = new_args[i];
        operators[i] = new_operators[i];
    }
    *argsc = new_argsc;

    args[*argsc] = NULL;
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


// ===========================================================================
// Advait code
// ===========================================================================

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

static void reap_background_jobs(void) {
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


/*
helper that waits for input and also wakes up when a child state changes
this lets shell collect finished background jobs even if you leave the shell
sitting on a prompt
*/
static int read_shell_char(void) {
    fflush(stdout);
    for (;;) {
        reap_background_jobs();

        fd_set input;
        FD_ZERO(&input);
        FD_SET(STDIN_FILENO, &input);
        // Unblock SIGCHLD atomically with waiting so an idle prompt can reap jobs.
        if (pselect(STDIN_FILENO + 1, &input, NULL, NULL, NULL, &input_mask) > 0) {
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
