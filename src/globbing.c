// Globbing: expanding unquoted * and ? patterns into matching file names.
#include "s3.h"

//Expands unquoted * and ? patterns in args. Returns -1 (and prints an error) if the expanded
//command would not fit in MAX_ARGS, instead of silently dropping the words that don't fit.
int expand_globs(char *args[], int *argsc, const int quoted[], RedirectType operators[]){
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
    for (int i = 0; i < *argsc; i++){ // loop through each token
        glob_t results;
        if (!quoted[i] && (strchr(args[i], '*') != NULL || strchr(args[i], '?') != NULL)){ // unquoted token containing * or ?
            if (glob(args[i], GLOB_NOCHECK, NULL, &results) == 0){ // use glob() function
                // every match needs a slot, plus one slot kept for the closing NULL
                if (new_argsc + results.gl_pathc > (size_t)(MAX_ARGS - 1)){
                    fprintf(stderr, "s3: too many arguments after expanding '%s' (%zu matches)\n", args[i], results.gl_pathc);
                    globfree(&results);
                    return -1;
                }
                for (size_t j = 0; j < results.gl_pathc; j++){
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
            // new_argsc can't overflow here: without expansion it never exceeds *argsc (< MAX_ARGS)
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
    return 0;
}
