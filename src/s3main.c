#include "s3.h"

int main(int argc, char *argv[]){
    int top_level = argc == 1;
    init_job_control(top_level);

    char line[MAX_LINE];
    char lwd[MAX_PATH_LEN] = "";
    init_lwd(lwd);

    // splitting line into commands and pipeline stages
    char *commands[MAX_ARGS];
    int background[MAX_ARGS];
    char *stages[MAX_PIPE_STAGES + 1];

    // subshells need a path that still works after cd
    char *resolved_path = realpath(argv[0], NULL);
    char *shell_path = resolved_path != NULL ? resolved_path : argv[0];

    do {
        if (top_level) {
            read_command_line(line, lwd);
        } else if (snprintf(line, sizeof(line), "%s", argv[1]) >= (int)sizeof(line)) {
            fprintf(stderr, "s3: command line too long\n");
            free(resolved_path);
            return EXIT_FAILURE;
        }

        int command_count;
        if (parse_command_list(line, commands, background, &command_count) < 0) {
            continue;
        }

        /*
        copy command text before pipeline parser modifies it in place
        the copy is what job displays
        */
        for (int i = 0; i < command_count; i++) {
            char command[MAX_LINE];
            strcpy(command, commands[i]);
            int stage_count;
            if (parse_pipe_stages(commands[i], stages, &stage_count) < 0) {
                continue;
            }
            if (stage_count > 0) {
                execute_job(stages, stage_count, background[i], command, shell_path, lwd);
            } else if (background[i]) {
                fprintf(stderr, "s3: missing command before '&'\n");
            }
        }
    } while (top_level);

    free(resolved_path);
    return EXIT_SUCCESS;
}
