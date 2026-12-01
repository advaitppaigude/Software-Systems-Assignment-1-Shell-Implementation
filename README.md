# Assignment 1: `s3` Shell Implementation

## Overview

This repository contains the implementation of **`s3` (Software Systems Shell)**, a custom Unix-like command-line shell written in C. The shell implements core features found in modern shells like Bash, including external command execution, I/O stream redirection, built-in directory navigation with a dynamic working-directory prompt, multi-stage pipelines, batched command execution, and nested subshells.

---

## Repository Structure

```text
├── src/
│   ├── s3main.c            # Main loop: read a line, split it into commands and run each one
│   ├── s3.h                # Shared constants, types and function declarations (grouped by file)
│   ├── prompt.c            # Custom prompt (user@host, ~ shortening, colours)
│   ├── input.c             # Reading a line in raw terminal mode (keys, Ctrl+C/D, Backspace)
│   ├── history.c           # Command history ring buffer and Up/Down arrows
│   ├── tab_completion.c    # Tab completion for commands ($PATH + built-ins), files and directories
│   ├── parser.c            # Splitting on ; & | and tokenizing commands (quotes, operators)
│   ├── globbing.c          # Wildcard expansion (* and ?)
│   ├── redirection.c       # Parsing and applying <, > and >>
│   ├── subshell.c          # Subshells ( ... ) run in a new s3 process
│   ├── cd.c                # The cd built-in and the previous directory (cd -)
│   ├── jobs.c              # Running commands and pipelines as jobs; &, fg, bg, jobs
│   └── txt/
│       └── phrases.txt     # Sample text file for testing shell commands
├── testing/                # Automated regression & verification test suites
│   ├── test_sec0_to_7.sh   # Master automated test suite (Sections 0–7, 68 tests)
│   ├── test_sec8_globbing.sh # Globbing, redirection, and usability (56 tests)
│   └── test_job_control.py  # Background execution and interactive job control
├── images/                 # Screenshots used in this README
│   ├── custom_prompt.png
│   └── tab_completition.png
├── assistance/             # Concept & system call study guides for Sections 1–8
├── TASKS.md                # Interactive sprint & test checklist
├── TESTS.md                # Table of every test case, grouped by feature
├── LICENSE
└── README.md
```

### Compiling and Running

From inside the `src/` directory:

```bash
gcc *.c -o s3
./s3
```

### Running the Master Automated Test Suite

From the repository root:

```bash
./testing/test_sec0_to_7.sh     # Runs all 68 tests covering Sections 0–7 (Core 70%)
./testing/test_sec8_globbing.sh # Runs 56 Section 8 regression tests
python3 testing/test_job_control.py
```

See [TESTS.md](TESTS.md) for a table of every test case, grouped by feature.

---
# Features Implemented

- Performs basic command execution of the form `<command> <param/file>`
- Commands with redirection < or > or >>
- cd support: `cd`, `cd <dir>`, `cd ..`, `cd -`, `cd ~` and `cd ~/<dir>` (rejects extra arguments)
- Pipe support for any length
- Batch support of any length
- Subshells of any length
- Nested subshells of any depth

## Stretch Goals Implemented
- Globbing
- Input and output redirection in the same command
- Ring buffered history
- Custom prompts
- Tab completion for commands and files
- Signal handling (Ctrl+C / Ctrl+\)
- Background jobs and foreground/background control

--- 
# How Stretch Goals work

#### Globbing works using functions from glob.h

Functions and types used from `glob.h` (in `expand_globs`):

- `glob(pattern, GLOB_NOCHECK, NULL, &results)` expands a pattern into the matching file names, sorted alphabetically. `GLOB_NOCHECK` makes it return the pattern unchanged when nothing matches, like Bash.
- `glob_t` holds the results: `gl_pathc` is the number of matches and `gl_pathv` is the array of matched paths.
- `globfree(&results)` frees the memory `glob()` allocated. Each match is copied with `strdup` first, so it is still valid after `globfree`.

Input cases handled:

| Input | Result |
|---|---|
| `echo *.c` | every `.c` file in `src/`, e.g. `cd.c globbing.c history.c ...` |
| `echo ??.c` | `cd.c` (each `?` matches exactly one character) |
| `echo txt/p?rase*.txt` | `txt/phrases.txt` (`*` and `?` combined, in a subdirectory) |
| `echo *.h txt/*.txt` | several patterns in one command are all expanded |
| `echo *.nonexistent` | `*.nonexistent` (no match, so left as typed) |
| `echo "*.c"` or `echo '*.c'` | `*.c` (quoted patterns are not expanded) |
| `find . -name "*.c"` | `*.c` is passed to `find` unexpanded |
| `cd t*t` | changes into `txt` |
| `wc -l < txt/*.txt` | works as a redirection filename |
| `cat txt/*.txt \| grep burn \| wc -l` | works inside pipelines |
| `(cd t*t ; ls *.txt)` | works inside subshells and batches |
| `echo /usr/bin/*` | very large expansions are capped at `MAX_ARGS` instead of overflowing |

#### Input and output redirection

The shell handles both input and output redirection in the same command, e.g. `sort < txt/phrases.txt > sorted.txt`.
This is done by searching for `<` and `>`/`>>` separately and storing each filename in its own field of a `Redirection` struct (`input_file` and `output_file`).

Main functions:

- `parse_redirection` uses the operator types recorded by the tokenizer. Quoted operators and glob matches remain ordinary words. The function stores the filenames in the `Redirection` struct and removes the operators and filenames from `args` before `execvp`. It rejects a missing filename and two redirections of the same direction (e.g. `< a < b`).
- `apply_redirection`: runs in the child process before `execvp`. It `open`s each file and uses `dup2` to connect it to `STDIN_FILENO` or `STDOUT_FILENO`, then `close`s the original descriptor.

#### Ring buffered history

Like in Bash, history is automatically triggered when up/down arrows are used. Only works when user is typing to shell not scripts.

The last `MAX_HISTORY` (100) commands are kept in a ring buffer. Once it is full, each new command overwrites the oldest one.

Main functions:

- `read_command_line`: switches the terminal into raw mode (turning off `ICANON` and `ECHO` with `tcsetattr`) so each key press can be read straight away, and passes arrow keys to `handle_history_arrows`.
- `handle_history_arrows`: reads the arrow-key escape sequence (`\033[A` for up, `\033[B` for down), moves through the history, and redraws the line with `\r\033[K` followed by the prompt and the recalled command.
- `add_to_history`: saves each command after Enter is pressed, skipping blank lines. It uses `history_start` and `history_count` to find the next slot in the ring buffer.

#### Custom prompts 

Using ANSI escape codes to change colour, and string concatenation to replace HOME with ~ as well as adding $USER.

![prompt](images/custom_prompt.png)

The prompt is built by `construct_shell_prompt`, which is called by `read_command_line` before every command. It uses:

- `getcwd` to get the current directory;
- `getenv("HOME")` and `strncmp` to check whether the directory is inside the home directory, and if so replace that part with `~`;
- `getenv("USER")` and `gethostname` for `user@host` (falling back to `user` and `localhost`);
- `snprintf` to put it all together with the ANSI colour codes.

When input comes from a script or pipe (`isatty(STDIN_FILENO)` returns 0), the plain `[cwd s3]$ ` prompt is used instead, so the escape codes don't end up in the output.

#### Tab completion for commands and files

Like history this only works for the user not scripts.

What gets completed depends on where the word is:

- **Commands:** if the word is at the start of the line, or straight after `;`, `|` or `(`, and has no `/` in it.
- **Files:** everywhere else, e.g. `cat txt/ph` → `cat txt/phrases.txt`. After `cd` only folders are offered (using `GLOB_MARK`, which adds a `/` to folder names), e.g. `cd t` → `cd txt/`.

**Commands** are found by searching every folder in the user's `$PATH` (`collect_path_commands`). The `PATH` string is copied with `strdup` and split on `:` with `strtok_r`, then each folder is read with `opendir`/`readdir`. A file is kept if its name starts with what was typed and `access(path, X_OK)` says it can be run. The shell also adds its built-ins (`cd`, `exit`, `fg`, `bg`, and `jobs`). The matches are sorted alphabetically with `qsort`, and duplicates (the same program in two `$PATH` folders) are removed.

**Files** use globbing: a `*` is added to the end of the typed word and passed to `glob()`:

```c
char pattern[MAX_LINE];
snprintf(pattern, sizeof(pattern), "%s*", &line[start]);
glob_t tab_results;
if (glob(pattern, 0, NULL, &tab_results) == 0){
    apply_tab_matches(line, len, start, shell_prompt, (const char * const *)tab_results.gl_pathv, tab_results.gl_pathc, second_tab);
    globfree(&tab_results); // release glob
}
```

Both kinds of matches then go through `apply_tab_matches`, which works like Bash:

1. **First Tab:** fills in the part that all matches have in common. With one match this completes the whole word. E.g. in a folder with `demo.c`, `demo.h` and `demo_main.c`, `echo d` → `echo demo` because all three start with `demo`.
2. **If there is nothing more to fill in**, the first Tab just beeps.
3. **Second Tab in a row:** lists all the matches on a new line, then redraws the prompt with the same partly typed input so the user can carry on typing. If there are more than 100 matches the user is asked `Display all N possibilities? (y/n)` first.

E.g. `cd` Tab beeps, because `cd`, `cd-drive`, `cd-info`... all share only `cd`. Pressing Tab again lists them all, with `cd` first since the list is sorted.

| Input | Result |
|---|---|
| `printen` Tab | `printenv` (found on `$PATH`) |
| `echo d` Tab (with `demo.c`, `demo.h`, `demo_main.c`) | `echo demo` (shared part filled in) |
| `echo s3` Tab Tab (in `src/`) | beep, then lists `s3.h s3main.c` |
| `echo s3m` Tab | `echo s3main.c` (single match) |
| `echo hi \| gre` Tab | `echo hi \| grep` (command after `\|`) |
| `g` Tab Tab | `Display all 269 possibilities? (y/n)` |

![tab completion](images/tab_completition.png)


#### Signal handling `(Ctrl+C / Ctrl+\)`

- The main shell ignores `Ctrl+C` and `Ctrl+\`.
- Child processes restore the default dispositions before executing a command. Subshells and their descendants share the job's process group, so terminal signals reach them together.

While the user is typing, the terminal is in raw mode for history and tab completion. `ISIG` is turned off as well, so Ctrl+C doesn't send a signal but arrives as the byte `3`. The shell then prints `^C`, throws away the typed line and shows a fresh prompt like Bash. Other control keys like Ctrl+\ or Ctrl+Z are ignored instead of being added to the line.

| Input | Result |
|---|---|
| `sleep 10` then Ctrl+C | `sleep` stops, shell keeps running |
| `sleep 10 \| cat` then Ctrl+C | whole pipeline stops |
| `(sleep 10)` then Ctrl+\ | subshell stops, shell keeps running |
| `echo half typed` then Ctrl+C | line thrown away, fresh prompt |

#### Job control

Job control allows the user to run a command, pipeline, or subshell in the background with `&`, for example `sleep 30 | cat &`. The shell prints `[job-id] pgid` and is ready for the next command. In a foreground job, Ctrl+Z stops the job and returns the prompt.

- `jobs` lists active jobs with their job number, `Running` or `Stopped` state, and command text. `+` marks the newest listed job and `-` marks the previous one.
- `fg` brings the latest job to the foreground and resumes it if stopped.
- `bg` resumes the latest stopped job in the background.
- `fg %2` and `bg %2` select job 2 explicitly.

The shell saves the command text before splitting it into pipeline stages. `jobs` refreshes the job table before printing it so completed jobs are removed and the listed states reflect any recent changes.

When the shell has a controlling terminal, `setpgid()` puts every stage of a job in the same process group, so Ctrl+Z and Ctrl+C reach the whole pipeline.
A separate launch pipe holds the children until the group is ready and, for a foreground job, the shell has handed over the terminal with `tcsetpgrp()`. This keeps a command such as `cat` from trying to read the terminal too early.
The shell uses `waitpid()` to track each child and takes back the terminal once every stage of the job has stopped or exited.
`fg` hands the terminal back to the job and restores any saved terminal settings before sending `SIGCONT`.
`bg` sends the same signal while the shell can keep the terminal.
When prompted, a `SIGCHLD` notification wakes `pselect()` so the shell can collect finished background processes even while waiting for keyboard inputs (a child status change wakes the shell even when nobody is typing). If there is no controlling terminal, background jobs default to `/dev/null` for standard input (unless the command redirects it).

---
# Design Decisions

#### Why `cd` runs in the shell itself
Every process has its own current directory. A standalone foreground `cd` runs with `run_cd` in the shell process so it affects subsequent commands. A `cd` within a pipeline or background job changes only the child process. `run_cd` also saves the old directory into `lwd` so `cd -` can go back.

#### How subshells work
For `( ... )` the shell doesn't parse the inside itself. It starts a new copy of `s3` and passes the text inside the brackets as `argv[1]`. When `s3` starts with an argument, it runs that one command line and exits. Because the copy is a separate process, a `cd` inside the brackets can't change the parent shell's directory. Nested subshells work the same way: each level of brackets starts another `s3`.

#### Why `;` and `|` are only split at the top level
In `(cd txt ; ls) | wc -l` the `;` belongs to the subshell, so splitting on it would break the command. `split_top_level` keeps track of how many brackets deep it is and whether it is inside quotes, and only splits when it is at depth 0 and outside quotes. The same function is used for both `;` (batches) and `|` (pipes).

#### Finding the `s3` program for subshells
At startup `realpath(argv[0])` saves the full path of the running `s3`. Without this, a subshell started after a `cd` would look for `./s3` in the new directory and fail.

---
# Known Limitations

| Limitation | Example | What happens |
|---|---|---|
| No `~` expansion outside `cd` | `ls ~` | `~` is passed as typed; `cd ~` and `cd ~/<dir>` do work |
| No variable expansion | `echo $HOME` | prints `$HOME` literally |
| No stderr redirection | `ls nosuch 2> err.txt`, `cmd 2>&1` | `2>` passes `2` to the program as an argument; `2>&1`, `>&` and `&>` are rejected with an error |
| Heredocs (`<<`) not supported | `cat << EOF` | read as two `<` operators |
| No cursor movement while typing | ← / →, Home, End, Delete | keys are ignored (no stray characters); only Backspace edits the line |
| History is not saved | restart `s3` | history starts empty each session |
| `exit` ignores a status code | `exit 3` | the shell exits with status 0 |
| Built-ins ignore redirection | `jobs > jobs.txt`, `cd /tmp < missing` | built-ins run inside the shell without applying the redirection: the output goes to the terminal and no file is created or checked |

---
# Who Did What

| Team Member | Areas |
|---|---|
| **Both** | Section 1 basic command execution (pair programmed) |
| **Advait** | combined redirection (`<`, `>`, `>>`), pipes of any length, subshells inside pipelines, job control, process-management tests |
|` **Ssssdsrivathsan** | `cd` and prompt, batched commands (`;`), subshells and nesting, globbing, history, tab completion, custom prompt, signal handling |

See [TASKS.md](TASKS.md) for the full task-by-task breakdown.
