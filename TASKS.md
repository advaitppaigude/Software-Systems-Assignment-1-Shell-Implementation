# `s3` Shell Implementation — Interactive Task Checklist

> **Tip:** On GitHub, you can click any checkbox below directly in the web view to mark tasks complete as you and your partner progress through each sprint.

---

## Sprint 0: Setup & Section 1 — Basic Commands (`feat/sec1-basics`)

### Setup & Environment (Both)
- [x] Clone repository and verify `gcc -Wall -Wextra -g *.c -o s3` compiles inside `src/`
- [x] Review starter code in `src/s3main.c`, `src/s3.h`, and `src/s3.c`
- [x] Review Lectures 2 & 3 on `fork()`, `execvp()`, and `wait()`

### Section 1 Implementation (Both — Pair Programming)
- [x] Implement `child(char *args[], int argsc)` using `execvp()` and handle execution errors (`perror` + `exit`)
- [x] Implement `launch_program(char *args[], int argsc)` using `fork()`
- [x] Handle built-in `exit` command so the parent shell exits cleanly
- [x] Handle empty input lines (pressing Enter with no command) without crashing or spawning stray processes

### Section 1 Verification Tests
- [x] `whoami`, `pwd`, `ls`, `ls -R`, `cal`, `cal -y`, `clear`
- [x] `man cat` and `less txt/phrases.txt` (interactive commands)
- [x] `cat txt/phrases.txt`, `uniq txt/phrases.txt`, `wc txt/phrases.txt`, `sort txt/phrases.txt`
- [x] `grep burn txt/phrases.txt` and `grep -n burn txt/phrases.txt`
- [x] `cp`, `touch`, `chmod`, `ls -l` on test files
- [x] `exit` terminates the `s3` shell session
- [x] Merge `feat/sec1-basics` into `main`

---

## Sprint 1: Sections 2 & 3 — Redirection & `cd`

### Advait (Person 1) — Section 2: Commands with Redirection (`feat/sec2-redirection`)
- [x] Declare redirection functions in `src/s3.h`
- [x] Implement `command_with_redirection(char line[])` to detect `<`, `>`, and `>>`
- [x] Implement parsing helper(s) to extract the redirection operator and target filename, and strip them from `args[]`
- [x] Implement output redirection (`>`) using `open()` (`O_WRONLY | O_CREAT | O_TRUNC`) and `dup2(..., STDOUT_FILENO)`
- [x] Implement append output redirection (`>>`) using `open()` (`O_WRONLY | O_CREAT | O_APPEND`) and `dup2(..., STDOUT_FILENO)`
- [x] Implement input redirection (`<`) using `open()` (`O_RDONLY`) and `dup2(..., STDIN_FILENO)`
- [x] Close the opened file descriptor after `dup2()` and handle `open()` errors gracefully
- [x] Implement `launch_program_with_redirection(char *args[], int argsc)`
- [x] **Test Section 2 commands:**
  - [x] `ls > txt/folder_contents.txt` and `ls -R > txt/folder_contents.txt`
  - [x] `echo "=== Full-Year Calendar ===" > txt/calendar.txt`
  - [x] `cal -y >> txt/calendar.txt`
  - [x] `tac txt/phrases.txt > txt/phrases_reversed.txt`
  - [x] `sort txt/phrases.txt > txt/phrases_sorted.txt`
  - [x] `head -n 5 txt/phrases.txt >> txt/phrases_sorted.txt`
  - [x] `wc txt/phrases.txt > txt/phrases_stats.txt`
  - [x] `grep June < txt/calendar.txt`
  - [x] `tr a-z A-Z < txt/phrases.txt`

### Srivathsan (Person 2) — Section 3: Support for `cd` & Dynamic Prompt (`feat/sec3-cd-prompt`)
- [x] Declare `cd` and `lwd` functions in `src/s3.h`
- [x] Implement `init_lwd(char lwd[])` using `getcwd()`
- [x] Update `construct_shell_prompt` and `read_command_line` to display the current working directory (e.g. `[/path/to/cwd s3]$ `)
- [x] Implement `is_cd(char line[])` to accurately detect `cd` commands (without false positives on commands starting with `"cd..."`)
- [x] Implement `run_cd(char *args[], int argsc, char lwd[])` using `chdir()`:
  - [x] Support standard relative/absolute paths (`cd txt`, `cd ..`, `cd .`)
  - [x] Support `cd` with no arguments (change to user's home directory via `getenv("HOME")`)
  - [x] Support `cd -` (switch to previous directory stored in `lwd` and update `lwd`)
  - [x] Update `lwd` before changing directory and handle invalid paths with `perror`
- [x] **Test Section 3 commands:**
  - [x] `cd txt` and verify prompt updates and `ls` lists `phrases.txt`
  - [x] `cd ..` and `cd .`
  - [x] `cd` (with no arguments) goes to home directory
  - [x] `cd -` toggles back and forth between the previous and current directories

### Sprint 1 Integration (Both)
- [x] Merge `feat/sec2-redirection` and `feat/sec3-cd-prompt` into `main`
- [x] Verify `s3main.c` matches the Section 3 control flow and passes both Redirection and `cd` tests

---

## Sprint 2: Sections 4 & 5 — Pipelines & Batched Commands

### Pre-Sprint Refactoring (Both)
- [x] Extract single-command execution logic (`cd` / redirection / basic command) into a reusable helper function
- [x] Agree on a parenthesis-aware delimiter splitting approach so `;` and `|` inside `(...)` are not split prematurely

### Advait (Person 1) — Section 4: Commands with Pipes (`feat/sec4-pipes`)
- [x] Implement detection function for pipelined commands (`|`)
- [x] Implement tokenizer to split a pipeline into individual stage strings (ignoring `|` inside parentheses)
- [x] Implement pipeline launcher supporting arbitrary pipeline lengths ($N$ stages):
  - [x] Create pipes using `pipe()` and wire stage $i$ `stdout` $\rightarrow$ stage $i+1$ `stdin` via `dup2()`
  - [x] Reuse existing basic and redirection child/launch logic for stages with `<`, `>`, or `>>`
  - [x] Close all unused pipe file descriptors in both parent and child processes
  - [x] Reap all child processes in the pipeline
- [x] **Test Section 4 commands:**
  - [x] `cat txt/phrases.txt | sort > txt/phrases_sorted.txt`
  - [x] `tr a-z A-Z < txt/phrases.txt | grep BURN | sort | wc -l` (expect `11`)
  - [x] `ps aux | grep python | sort -k 3 -nr | head`
  - [x] Verify mid-pipeline output redirection (`>`) behavior

### Srivathsan (Person 2) — Section 5: Batched Commands (`feat/sec5-batches`)
- [x] Implement detection/splitting for batched commands separated by `;` (ignoring `;` inside parentheses)
- [x] Ensure tokenization does not break when sub-commands also tokenize arguments (avoid nested `strtok` global-state bugs)
- [x] Execute each batched command/pipeline sequentially regardless of whether the previous command succeeded or failed
- [x] **Test Section 5 commands:**
  - [x] `mkdir results ; cat txt/phrases.txt | sort | tac > results/rev_sort_phr.txt ; echo "Processing complete."`
  - [x] Batch containing `cd` followed by a command in the new directory (e.g. `cd txt ; ls ; cd -`)

### Sprint 2 Integration (Both)
- [x] Merge `feat/sec4-pipes` and `feat/sec5-batches` into `main`
- [x] Verify combined batch + pipeline + redirection + `cd` commands work end-to-end

---

## Sprint 3: Sections 6 & 7 — Subshells & Nested Subshells (`feat/sec6-7-subshells`)

### Srivathsan (Person 2) — Subshell Parsing, Execution & Arbitrary Nesting (Sections 6 & 7)
- [x] Implement subshell detection for commands wrapped in `(...)`
- [x] Implement parenthesis-matching/stripping logic (using depth counter/stack) to support arbitrary nesting levels `((...))`
- [x] Update `main(int argc, char *argv[])` (or child subshell handler) so a spawned child `s3` process can execute a subshell command string
- [x] Verify environment isolation: `cd` or state changes inside `(...)` do not affect the parent shell after the subshell finishes
- [x] Write command parsing tests covering batches, pipes, whitespace edge cases, and deeply nested subshells

### Advait (Person 1) — Pipeline Subshell Integration & Process-Management Tests
- [x] Support launching a subshell as a stage within a pipeline with `stdin`/`stdout` redirected to pipe ends
- [x] Verify subshells with file redirection (e.g. `(cd txt ; cat phrases.txt) > out.txt`)
- [x] Write process-management tests verifying no zombie processes or leaked file descriptors remain

### Sprint 3 Verification Tests & Core 70% Sign-off (Both)
- [x] `echo "Start processing..." ; (cd /var/log ; cat syslog | sort > sorted_syslog.txt) ; echo "Finished writing sorted log." ; date`
- [x] `(cd /var/log ; cat syslog) | sort | head`
- [x] Nested subshells test: e.g. `(cd txt ; (cat phrases.txt | grep burn) | wc -l) ; pwd` (verify `pwd` is unchanged)
- [x] Merge `feat/sec6-7-subshells` into `main`

---

## Sprint 4: Section 8 — Stretch Goals, Polish & Submission

### Candidate Stretch Goals (Select 1–2+ as a Pair)
- [x] **Combined Input & Output Redirection (Advait - Person 1):** Support `<` and `>`/`>>` in the same command (e.g. `sort < txt/phrases.txt > txt/sorted_output.txt`)
- [x] **Wildcard Globbing (Srivathsan - Person 2):** Expand `*` and `?` filename patterns in command arguments
  - [x] Quoted patterns (`"*.c"`, `'*'`) are left unexpanded, like Bash
- [x] **Usability Enhancements (Srivathsan - Person 2):** Command history, tab completion, or enhanced custom prompt
  - [x] Ring-buffered command history (last 100 commands) with Up/Down arrows
  - [x] Enhanced custom prompt (`user@host`, `~` shortening, ANSI colours)
  - [x] Tab completion fills in the common prefix of all matches
  - [x] First Tab beeps when nothing can be added; second Tab lists matches (asks before showing more than 100)
  - [x] Command completion searches `$PATH` instead of a fixed list (sorted, duplicates removed)
  - [x] Tab after `cd` only offers directories (`cd t<TAB>` -> `cd txt/`)
  - [x] `cd ~` / `cd ~/<dir>` expand `~` to `$HOME`, and `cd` rejects extra arguments
- [x] **Signal Handling (Srivathsan - Person 2):** Ctrl+C / Ctrl+\ stop the running program but not the shell
  - [x] Shell ignores `SIGINT`/`SIGQUIT`; children reset them to `SIG_DFL` before `execvp`
  - [x] Ctrl+C while typing discards the line and shows a fresh prompt; other control keys are ignored
- [x] **Job Control (Advait - Person 1):** Background execution (`&`) and `fg`, `bg`, and `jobs` built-ins

### Final Code Quality & Submission Checklist (Both)
- [x] Compile with `gcc -Wall -Wextra -g *.c -o s3` and resolve all compiler warnings
- [x] Review code for functional decomposition, consistent naming, and clear comments
- [x] Update `README.md` with final documentation of implemented features and stretch extensions
- [x] Ensure no temporary test files or compiled binaries are tracked in Git (`git status` is clean)
