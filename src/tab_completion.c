// Tab completion: commands from $PATH and built-ins, files via glob(), directories only after cd.
#include "s3.h"

static const char *const builtins[] = {"cd", "exit", "fg", "bg", "jobs"};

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
void handle_tab_completion(char line[], int *len, const char shell_prompt[], int second_tab){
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
