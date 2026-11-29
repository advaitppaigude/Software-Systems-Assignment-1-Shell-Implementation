#include "s3.h"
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

//Handles Up/Down arrow ANSI escape sequences to navigate command history
static void handle_history_arrows(char line[], int *len, int *hist_idx, const char shell_prompt[]){
    int d = getchar();
    if (d == '['){
        int e = getchar();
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
        }else if (count > 100){ // many matches: ask before printing them all
            printf("\nDisplay all %zu possibilities? (y/n) ", count);
            fflush(stdout); // raw mode: make sure the question shows before waiting for a key
            int input = getchar();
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
                matches[count++] = name;
            }
        }
        closedir(d);
    }
    free(path_copy);
    //check for cd or exit this is handled by the shell itself
    if (strncmp("cd", prefix, prefix_len) == 0){
        if (count < max){
            char *command = strdup("cd");
            if (command != NULL){
                matches[count++] = command;
            }
        }
    }
    if (strncmp("exit", prefix, prefix_len) == 0){
        if (count < max){
            char *command = strdup("exit");
            if (command != NULL){
                matches[count++] = command;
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
            matches[w++] = matches[i];
        }
    } 
    return w;
}

//Returns 1 if the word starting at start is the argument of a cd command (e.g. "cd t", "ls ; cd t")
static int is_cd_argument(const char line[], int start){
    int k = start - 1;
    while ((k >= 0) && (line[k] != ';') && (line[k] != '|') && (line[k] != '(')){ // go back to the start of this command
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
    while (start > 0 && line[start - 1] != ' '){ // grab the start index of the latest word
        start--;
    }
    if (start < *len){
        //command search 
        int prev = start - 1;
        while (prev >= 0 && line[prev] == ' '){
            prev--;
        }
        if ((prev < 0 || line[prev] == ';' || line[prev] == '|' || line[prev] == '(') && (strchr(&line[start], '/') == NULL)){
            char *matches[1024];
            size_t match_count = collect_path_commands(&line[start], matches, 1024);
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
                                dirs[dir_count++] = tab_results.gl_pathv[i];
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

    if (isatty(STDIN_FILENO) == 0){ // check if a script is using shell or user
        if (fgets(line, MAX_LINE, stdin) == NULL){ // use legacy method for scripts/pipes
            if (feof(stdin)){
                exit(0);
            }
            perror("fgets failed");
            exit(1);
        }
        //Remove newline (enter)
        size_t n = strlen(line);
        if (n > 0 && line[n - 1] == '\n'){
            line[n - 1] = '\0';
        }
    }else{ 
        // the user has entered a command 
        tcgetattr(STDIN_FILENO, &orig_term); // store terminal attributes before checking for arrow keys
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
            int c = getchar();
            if (c == EOF || c == 4){ // handle Ctrl+D or EOF
                if (c == EOF || len == 0){
                    tcsetattr(STDIN_FILENO, TCSANOW, &orig_term); // restore previous terminal attributes
                    putchar('\n');
                    exit(0);
                }
            }else if (c == 3){
                printf("^C\n%s", shell_prompt);
                len = 0;
                line[0] = '\0';
            }else if (c == '\n'){ //user presses enter to start new command
                line[len] = '\0';
                putchar('\n');
                break;
            }else if (c == 127 || c == '\b'){ // remove characters when backspace is entered
                if (len > 0){
                    len--;
                    line[len] = '\0';
                    printf("\b \b");
                }
            }else if (c == '\033'){ // arrow keys pressed
                handle_history_arrows(line, &len, &hist_idx, shell_prompt);
            }else if (c == '\t'){ // tab entered try to complete command
                handle_tab_completion(line, &len, shell_prompt, second_tab);
                last_key_was_tab = 1;
            }else{ // normal ASCII character entered so display it
                if ((c >= 32) && (len < MAX_LINE -1)){ // ignore other control keys (e.g. Ctrl+\, Ctrl+Z)
                    line[len++] = c;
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
void parse_command(char line[], char *args[], int *argsc){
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
        quoted[*argsc] = 0;
        args[(*argsc)++] = &token_buf[buf_pos];
        if (line[i] == '<' || line[i] == '>'){ //check for redirection also handles multiple directions
            token_buf[buf_pos++] = line[i++];
            if (line[i - 1] == '>' && line[i] == '>' && buf_pos < sizeof(token_buf) - 1){// check for >>
                token_buf[buf_pos++] = line[i++];
            }
        }else{ //tokenise normal input whilst also handling quotes
            int in_single = 0;
            int in_double = 0;
            while ((line[i] != '\0') && (buf_pos < (sizeof(token_buf) - 1))){
                if (line[i] == '\'' && !in_double){
                    in_single = !in_single;
                    quoted[*argsc - 1] = 1;
                    i++;
                }else if (line[i] == '"' && !in_single){
                    in_double = !in_double;
                    quoted[*argsc - 1] = 1;
                    i++;
                }else if (!in_single && !in_double && ((line[i] == ' ') || (line[i] == '\t') || (line[i] == '<') || (line[i] == '>'))){
                    break;
                }else{
                    token_buf[buf_pos++] = line[i++];
                }
            }
        }
        token_buf[buf_pos++] = '\0';
    }

    args[*argsc] = NULL; //args must be null terminated

    expand_globs(args, argsc, quoted);
}

void init_lwd(char lwd[]){
    if (getcwd(lwd, MAX_PATH_LEN) == NULL){ //writes getcwd to lwd
        perror("getcwd failed");
    }
}

int is_cd(char line[]){
    int i = 0; //getting rid of leading spaces
    while (line[i] == ' ') {
        i++;
    }
    if (line[i] =='c' && line[i+1] == 'd' && (line[i+2] == ' ' || line[i+2] == '\0')) {
        return 1;
    }else{
        return 0;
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

// Splits line in-place on delim only outside quotes and subshell parentheses
static void split_top_level(char line[], char delim, char *parts[], int *count){
    int i = 0;
    int shell_depth = 0;
    int in_single = 0;
    int in_double = 0;

    *count = 0;
    parts[(*count)++] = &line[0];

    while (line[i] != '\0') {
        if (line[i] == '\'' && !in_double) {
            in_single = !in_single;
        } else if (line[i] == '"' && !in_single) {
            in_double = !in_double;
        } else if (!in_single && !in_double) {
            if (line[i] == '(') {
                shell_depth++;
            } else if (line[i] == ')' && shell_depth > 0) {
                shell_depth--;
            } else if (line[i] == delim && shell_depth == 0 && *count < MAX_ARGS - 1) {
                line[i] = '\0';
                parts[(*count)++] = &line[i + 1];
            }
        }
        i++;
    }
    parts[*count] = NULL;
}

void parse_batched_commands(char line[], char *batch_cmds[], int *batch_count){
    split_top_level(line, ';', batch_cmds, batch_count);
}

int is_subshell(char line[]){
    int start, end;
    return find_subshell_bounds(line, &start, &end);
}

// take subshell remvoe outer brackets then call new shell instance
static int prepare_subshell_command(char line[], char shell_path[], char *sub_args[3], Redirection *redir){
    int start, end;
    if (!find_subshell_bounds(line, &start, &end)){
        return 0;
    }
    line[end] = '\0'; // replace closing ')' with '\0'
    sub_args[0] = shell_path;
    sub_args[1] = &line[start + 1];
    sub_args[2] = NULL;
    redir->input_file = NULL;
    redir->output_file = NULL;
    redir->output_type = REDIR_NONE;

    char *trail_args[MAX_ARGS];
    int trail_argsc = 0;
    parse_command(&line[end + 1], trail_args, &trail_argsc);
    if (trail_argsc > 0){
        if ((parse_redirection(trail_args, &trail_argsc, redir) < 0) || (trail_argsc > 0)){
            return -1;
        }
    }
    return 1;
}

void launch_subshell(char line[], char shell_path[]){
    char *sub_args[3];
    Redirection redir;
    if (prepare_subshell_command(line, shell_path, sub_args, &redir) == 1){
        launch_program(sub_args, 2, &redir);
    }
}

//check if there is a subshell and if so find its start and end
int find_subshell_bounds(char line[], int *start, int *end){
    int i = 0; //getting rid of leading spaces
    while (line[i] == ' ') {
        i++;
    }

    if (line[i] != '('){ // no subshell
        return 0;
    }
    *start = i;
    int shell_depth = 0;
    while (line[i] != '\0') {
        if (line[i] == '(') {
            shell_depth++;
        } else if (line[i] == ')') {
            shell_depth--;
            if (shell_depth == 0) {
                int j = i + 1;
                while (line[j] == ' ') j++;
                if (line[j] != '\0' && line[j] != '>' && line[j] != '<') {
                    return 0; // Something like "| sort" follows ')', so not a standalone subshell!
                }
                *end = i;
                return 1;
            }
        }
        i++;
    }
    return 0;
}

void expand_globs(char *args[], int *argsc, const int quoted[]){
    static char *glob_allocs[MAX_ARGS];
    static int glob_alloc_count = 0;
    for (int i = 0; i < glob_alloc_count; i++) {
        free(glob_allocs[i]);
    }
    glob_alloc_count = 0;

    // create new copy of args and argsc to store glob outputs
    char *new_args[MAX_ARGS];
    int new_argsc = 0;
    for (int i = 0; ((i < *argsc) && (new_argsc < MAX_ARGS - 1)); i++){ // loop through each token
        glob_t results;
        if (!quoted[i] && (strchr(args[i], '*') != NULL || strchr(args[i], '?') != NULL)){ // unquoted token containing * or ?
            if (glob(args[i], GLOB_NOCHECK, NULL, &results) == 0){ // use glob() function
                for (size_t j = 0; j < results.gl_pathc && new_argsc < MAX_ARGS - 1; j++){
                    char *dup = strdup(results.gl_pathv[j]);
                    if (dup != NULL) {
                        glob_allocs[glob_alloc_count++] = dup;
                        new_args[new_argsc++] = dup; // append args with glob results
                    }
                }
                globfree(&results);
            }
        }else{
            new_args[new_argsc++] = args[i]; // quoted or no wildcard: keep the token literally
        }
    }

    //update args and argsc 
    for (int i = 0; i < new_argsc; i++) { 
        args[i] = new_args[i];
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

//Launch related functions
void child(char *args[], int argsc)
{
    (void)argsc;
    //Replace child process image with the target command binary
    execvp(args[ARG_PROGNAME], args);
    // wont reach the code below if execvp successful
    perror("execvp");
    _exit(EXIT_FAILURE);
}

void launch_program(char *args[], int argsc, Redirection *redir)
{
    if (args[ARG_PROGNAME] == NULL) {
        return;
    }
    else {
        //Handle 'exit' in parent shell so the shell itself exits
        if (strcmp(args[ARG_PROGNAME], "exit") == 0) {
            exit(EXIT_SUCCESS);
        }
    
        int rc = fork();
    
        if (rc < 0) {
            perror("fork");
        }
        else if (rc == 0) {
            signal(SIGINT, SIG_DFL);  // restore default so Ctrl+C can stop the program
            signal(SIGQUIT, SIG_DFL);
            int redir_status = apply_redirection(redir);
            if (redir_status < 0) {
                _exit(EXIT_FAILURE);
            }
            else {
                child(args, argsc);
            }
        }
    }
}

static void reset_redirection(Redirection *redir) {
    redir->input_file = NULL;
    redir->output_file = NULL;
    redir->output_type = REDIR_NONE;
}

int parse_redirection(char *args[], int *argsc, Redirection *redir) {
    reset_redirection(redir);

    int new_argsc = 0;
    for (int i = 0; i < *argsc; i++) {
        int comp_output = strcmp(">", args[i]);
        int comp_input = strcmp("<", args[i]);
        int comp_append = strcmp(">>", args[i]);

        if (comp_output == 0 || comp_input == 0 || comp_append == 0) {
            if (i + 1 >= *argsc) { // no filename given
                reset_redirection(redir);
                fprintf(stderr, "missing redirection filename \n");
                return -1;
            }
            if (strcmp(">", args[i + 1]) == 0 || strcmp("<", args[i + 1]) == 0 || strcmp(">>", args[i + 1]) == 0) {
                reset_redirection(redir);
                fprintf(stderr, "cannot provide redirection operator as filename \n");
                return -1;
            }
            if (comp_input == 0) {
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
                redir->output_type = (comp_output == 0) ? REDIR_OUTPUT : REDIR_APPEND;
            }
            i++; // skip filename token
        } else {
            args[new_argsc++] = args[i];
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

int parse_pipe_stages(char line[], char *pipe_stages[], int *num_stages) {
    *num_stages = 0;

    int k = 0;
    while (line[k] == ' ') k++;
    if (line[k] == '\0') {
        return 0;
    }

    split_top_level(line, '|', pipe_stages, num_stages);

    if (*num_stages > 1) {
        for (int s = 0; s < *num_stages; s++) {
            int idx = 0;
            while (pipe_stages[s][idx] == ' ') idx++;
            if (pipe_stages[s][idx] == '\0') {
                fprintf(stderr, "shell: malformed pipeline\n");
                return -1;
            }
        }
    }
    return 0;
}

// Wires pipe descriptors and executes a single pipeline stage in the child process.
static void run_pipeline_child(char *stage, int prev_read_fd, int pipefd[2], int is_last, char shell_path[]) {
    if (prev_read_fd != -1) {
        if (dup2(prev_read_fd, STDIN_FILENO) == -1) {
            perror("connection to current stdin failed");
            _exit(EXIT_FAILURE);
        }
        close(prev_read_fd);
    }

    if (!is_last) {
        if (dup2(pipefd[1], STDOUT_FILENO) == -1) {
            perror("connection to current stdout failed");
            _exit(EXIT_FAILURE);
        }
        close(pipefd[0]);
        close(pipefd[1]);
    }

    char *sub_args[3];
    Redirection stage_redir;
    int sub_rc = prepare_subshell_command(stage, shell_path, sub_args, &stage_redir);
    if (sub_rc < 0) {
        _exit(EXIT_FAILURE);
    } else if (sub_rc == 1) {
        if (apply_redirection(&stage_redir) < 0) {
            _exit(EXIT_FAILURE);
        }
        child(sub_args, 2);
    } else {
        char *stage_args[MAX_ARGS];
        int stage_argsc = 0;
        parse_command(stage, stage_args, &stage_argsc);
        if (parse_redirection(stage_args, &stage_argsc, &stage_redir) < 0) {
            _exit(EXIT_FAILURE);
        }
        if (apply_redirection(&stage_redir) < 0) {
            _exit(EXIT_FAILURE);
        }
        child(stage_args, stage_argsc);
    }
    _exit(EXIT_FAILURE);
}

int launch_pipeline_stages(char *pipe_stages[], int num_stages, char shell_path[]) {
    int prev_read_fd = -1;
    int pipefd[2];
    pid_t pids[MAX_ARGS];
    int launched = 0;
    int error = 0;

    for (int i = 0; i < num_stages; i++) {
        int is_last = (i == num_stages - 1);

        if (!is_last && pipe(pipefd) == -1) {
            perror("pipe failed");
            error = -1;
            break;
        }

        int rc = fork();
        if (rc == 0) {
            signal(SIGINT, SIG_DFL);  // restore default so Ctrl+C can stop the program
            signal(SIGQUIT, SIG_DFL);
            run_pipeline_child(pipe_stages[i], prev_read_fd, pipefd, is_last, shell_path);
        } else if (rc > 0) {
            pids[launched++] = rc;
            if (prev_read_fd != -1) {
                close(prev_read_fd);
            }
            if (!is_last) {
                close(pipefd[1]);
                prev_read_fd = pipefd[0];
            } else {
                prev_read_fd = -1;
            }
        } else {
            perror("fork");
            if (!is_last) {
                close(pipefd[0]);
                close(pipefd[1]);
            }
            error = -1;
            break;
        }
    }

    if (error == -1) {
        if (prev_read_fd != -1) {
            close(prev_read_fd);
        }
        for (int j = 0; j < launched; j++) {
            kill(pids[j], SIGTERM);
        }
    }

    for (int i = 0; i < launched; i++) {
        if (waitpid(pids[i], NULL, 0) == -1) {
            perror("waitpid");
        }
    }

    return error;
}
