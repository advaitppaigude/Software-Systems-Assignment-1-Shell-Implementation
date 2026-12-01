# `s3` Test Cases

Every test case in the three automated test suites, grouped by feature.

| Suite | Covers | Tests |
|---|---|---|
| [`testing/test_sec0_to_7.sh`](testing/test_sec0_to_7.sh) | Sections 0–7 (core features) | 68 |
| [`testing/test_sec8_globbing.sh`](testing/test_sec8_globbing.sh) | Section 8 (stretch goals) | 56 |
| [`testing/test_job_control.py`](testing/test_job_control.py) | Job control (stretch goal) | 5 |

Run them from the repository root:

```bash
./testing/test_sec0_to_7.sh
./testing/test_sec8_globbing.sh
python3 testing/test_job_control.py
```

Most tests run the same command in `s3` and in Bash and check that the output (and any files created) match. The interactive tests (prompt, history, tab completion, Ctrl+D, job control) run `s3` in a pseudo-terminal so it behaves as if a user were typing.

---

# Core Features (`test_sec0_to_7.sh`)

## Setup & Compilation (2)

| # | Test | Checks |
|---|---|---|
| 1 | Source files exist | `s3main.c`, `s3.h` and all 10 feature files (`prompt.c`, `input.c`, ... `jobs.c`) are in `src/` |
| 2 | Clean compile | `gcc -Wall -Wextra -g *.c -o s3` gives no warnings |

## Basic Commands & Process Lifecycle (21)

| # | Test | Checks |
|---|---|---|
| 1 | `exit` built-in | shell exits immediately with status 0 |
| 2 | Empty input | empty and whitespace-only lines do nothing and don't crash |
| 3 | No debug output | no stray PID prints in stdout |
| 4 | `whoami` | output matches Bash |
| 5 | `pwd` | output matches Bash |
| 6 | `ls` | output matches Bash |
| 7 | `ls -R` | output matches Bash |
| 8 | `cal` | output matches Bash |
| 9 | `cal -y` | output matches Bash |
| 10 | `cat txt/phrases.txt` | output matches Bash |
| 11 | `uniq txt/phrases.txt` | output matches Bash |
| 12 | `wc txt/phrases.txt` | output matches Bash |
| 13 | `sort txt/phrases.txt` | output matches Bash |
| 14 | `grep burn txt/phrases.txt` | output matches Bash |
| 15 | `grep -n burn txt/phrases.txt` | output matches Bash |
| 16 | File operations | `touch`, `cp`, `chmod a-w` and `ls -l` all work |
| 17 | Invalid command | prints the `execvp` error, child exits, shell keeps running |
| 18 | Several commands in a row | run and are reaped in order |
| 19 | Quoted arguments | spaces inside `"..."` and `'...'` are kept |
| 20 | Argument capacity | accepts a full argument list with trailing whitespace and rejects excess tokens before they can be dropped |
| 21 | End of piped input | shell exits with status 0 at EOF without needing `exit` |

## Redirection `<`, `>`, `>>` (14)

| # | Test | Checks |
|---|---|---|
| 1 | `ls > txt/folder_contents.txt` | output and created file match Bash |
| 2 | `ls -R > txt/folder_contents.txt` | output and created file match Bash |
| 3 | `echo === Full-Year Calendar === > txt/calendar.txt` | output and created file match Bash |
| 4 | `cal -y >> txt/calendar.txt` | appends; file matches Bash |
| 5 | `tac txt/phrases.txt > txt/phrases_reversed.txt` | output and created file match Bash |
| 6 | `sort txt/phrases.txt > txt/phrases_sorted.txt` | output and created file match Bash |
| 7 | `head -n 5 txt/phrases.txt >> txt/phrases_sorted.txt` | appends; file matches Bash |
| 8 | `wc txt/phrases.txt > txt/phrases_stats.txt` | output and created file match Bash |
| 9 | `grep June < txt/calendar.txt` | input redirection matches Bash |
| 10 | `tr a-z A-Z < txt/phrases.txt` | input redirection matches Bash |
| 11 | `echo hello >` | missing filename rejected without crashing |
| 12 | `echo hello > <` | operator used as a filename rejected |
| 13 | `> a.txt > b.txt` | two output redirections rejected |
| 14 | Missing input file | `open failed` error printed, shell continues |

## `cd` & Prompt (9)

| # | Test | Checks |
|---|---|---|
| 1 | Prompt shows current directory | prompt updates after `cd txt` |
| 2 | `cd txt` | changes directory; `ls` then lists `phrases.txt` |
| 3 | `cd .` and `cd ..` | stay in place / go to the parent |
| 4 | `   cd txt` | leading spaces still detected as `cd` |
| 5 | `cd /tmp` | absolute path works |
| 6 | `cd` | goes to `$HOME` |
| 7 | `cd -` at startup | goes to the starting directory |
| 8 | `cd -` repeatedly | toggles between the last two directories |
| 9 | `cd bad_folder_xyz` | error printed, directory and `cd -` target unchanged |

## Pipes `|` (7)

| # | Test | Checks |
|---|---|---|
| 1 | `cat txt/phrases.txt \| sort > txt/pipe_phrases_sorted.txt` | pipe with output redirection (assignment example) |
| 2 | `tr a-z A-Z < txt/phrases.txt \| grep BURN \| sort \| wc -l` | 4 stages with input redirection (assignment example) |
| 3 | `cat txt/phrases.txt \| sort \| uniq \| wc -l > txt/unique_count.txt` | multi-stage pipe with output redirection |
| 4 | `cat txt/phrases.txt \| sort > txt/mid_redir.txt \| wc -l` | redirection in the middle writes the file and sends EOF to the next stage |
| 5 | `cmd \|`, `\| cmd`, `cmd \| \| cmd` | malformed pipelines rejected without crashing |
| 6 | File descriptor leaks | shell closes every pipe end it opened |
| 7 | 128-stage pipeline | carries output through every stage, past the old 127-stage cap |

## Batched Commands `;` (7)

| # | Test | Checks |
|---|---|---|
| 1 | `echo alpha ; echo beta ; echo gamma` | run in order |
| 2 | `mkdir results ; cat txt/phrases.txt \| sort \| tac > results/rev_sort_phr.txt ; echo Processing complete.` | assignment example |
| 3 | `cd txt ; ls ; cd - ; pwd` | `cd` inside a batch |
| 4 | Failing command in a batch | later commands still run |
| 5 | `;` inside `( ... )` | not split too early |
| 6 | `;` and `\|` inside quotes | not treated as separators |
| 7 | Unmatched `)` | doesn't break `;` splitting |

## Subshells & Nested Subshells `( ... )` (8)

| # | Test | Checks |
|---|---|---|
| 1 | `(cd txt ; pwd ; ls)` | `cd` inside doesn't change the parent shell's directory |
| 2 | `echo Start processing... ; (cd var/log ; cat syslog \| sort > sorted_syslog.txt) ; echo Finished writing sorted log. ; pwd` | assignment example 1 |
| 3 | `(cd var/log ; cat syslog) \| sort \| head` | assignment example 2 (subshell in a pipe) |
| 4 | `(cd txt ; cat phrases.txt) > sub_redir_out.txt` | redirection after a subshell |
| 5 | `(cd txt ; pwd) ; (cd /tmp ; pwd) ; pwd` | several subshells on one line |
| 6 | `(cd txt ; (pwd ; ls) ; pwd) ; pwd` | 2 levels of nesting |
| 7 | `(cd txt ; (cat phrases.txt \| grep burn) \| wc -l) ; pwd` | nested subshell inside a pipe |
| 8 | `((((((cd txt ; wc -l < phrases.txt)))))) ; ...` | 6 levels of nesting |

---

# Stretch Goals (`test_sec8_globbing.sh`)

## Compilation (1)

| # | Test | Checks |
|---|---|---|
| 1 | Clean compile | `gcc -Wall -Wextra -g` gives no warnings |

## Globbing (14)

| # | Test | Checks |
|---|---|---|
| 1 | `echo *.c` | `*` expands, same as Bash |
| 2 | `wc -l txt/*.txt` | pattern in a subfolder |
| 3 | `echo *.h txt/*.txt` | several patterns in one command |
| 4 | `echo ??.c` | `?` matches one character (`cd.c`) |
| 5 | `echo s3.?` | `?` in the extension |
| 6 | `echo txt/p?rase*.txt` | `*` and `?` together |
| 7 | `echo *.nonexistent_ext_xyz` | no match → left as typed |
| 8 | `cd t*t` | works with `cd` |
| 9 | `wc -l < txt/*.txt` | works as a redirection filename |
| 10 | `cat txt/*.txt \| grep burn \| wc -l` | works in a pipeline |
| 11 | `(cd t*t ; ls *.txt) ; pwd` | works in subshells and batches |
| 12 | `echo * > out.txt` with 200 files | expansion past `MAX_ARGS` is rejected with an error; nothing runs (no `out.txt`) and the shell continues |
| 13 | `echo "*.c"` | double-quoted pattern not expanded |
| 14 | `echo 's3.?'` | single-quoted pattern not expanded |

## Quoted Patterns (2)

| # | Test | Checks |
|---|---|---|
| 1 | `find . -name "*.c"` | `*.c` reaches `find` unexpanded; matches Bash |
| 2 | `echo "*.h" *.h` | quoted one kept, unquoted one expanded |

## `cd` Improvements & Parse Errors (5)

| # | Test | Checks |
|---|---|---|
| 1 | `cd txt extra` | rejected with `too many arguments`, directory unchanged |
| 2 | `cd ~` and `cd ~/.` | `~` expands to `$HOME` |
| 3 | `echo hi 2>&1`, `echo a >& f`, `echo b &> f` | rejected with an error instead of splitting at `&` into a background job |
| 4 | `echo :( ; echo second` | unclosed `(` reported as a syntax error, not silently swallowing the `;` |
| 5 | `echo "hello; echo x` and `echo 'abc` | unterminated quotes reported as errors |

## Custom Prompt (6)

| # | Test | Checks |
|---|---|---|
| 1 | Piped input | plain `[cwd s3]$ ` prompt kept for scripts |
| 2 | Terminal | shows `user@host` |
| 3 | Terminal | `$HOME` shortened to `~` |
| 4 | Terminal, `cd /tmp` | full path shown outside `$HOME` |
| 5 | Terminal, `HOME=""` | empty `HOME` doesn't shorten every path to `~` (shows `/tmp`) |
| 6 | Terminal | ANSI colours present and reset afterwards |

## Command History (7)

| # | Test | Checks |
|---|---|---|
| 1 | Up arrow | recalls the previous command, skipping blank lines |
| 2 | Up arrow several times | goes back through older commands |
| 3 | Down arrow | goes forward to newer commands |
| 4 | Down past the newest | clears the line |
| 5 | Backspace | deletes characters from the line and the screen |
| 6 | More than 100 commands | oldest (#1–#5) dropped, latest 100 (#6–#105) kept |
| 7 | Delete, Home, End, Page Up/Down, Ctrl+Arrow | ignored; no stray characters such as `~` added to the line |

## Tab Completion (14)

| # | Test | Checks |
|---|---|---|
| 1 | `wc -l txt/ph` Tab | single file match completes and runs |
| 2 | History after Tab | full completed command is saved, not the partial one |
| 3 | `echo demo.` Tab | several matches, nothing to add → beep, no list (run in a test folder holding `demo.c`, `demo.h`, `demo_main.c`) |
| 4 | `echo demo.` Tab Tab | second Tab lists `demo.c demo.h` and redraws the line |
| 5 | `echo d` Tab | fills in the shared part `demo` |
| 6 | Typing after a list | `c` Enter runs `echo demo.c` |
| 7 | `whoa` Tab | single command match → `whoami` and runs |
| 8 | `who` Tab Tab | lists `who whoami` from `$PATH`, each once |
| 9 | `printen` Tab | finds `printenv` on `$PATH` |
| 10 | `job` Tab | completes the built-in `jobs` and runs it |
| 11 | `fg` Tab Tab | lists the built-in `fg` alongside `$PATH` programs such as `fgrep` |
| 12 | `cd s` Tab Tab / `cd t` Tab | only folders after `cd`: no files offered, `cd txt/` |
| 13 | After `;`, `\|` and `(` | command completion still used |
| 14 | Ctrl+D | ignored on a non-empty line; exits with status 0 on an empty line |

## Combined & Unspaced Redirection (7)

| # | Test | Checks |
|---|---|---|
| 1 | `echo alpha>f`, `echo beta>>f`, `cat<f`, `(echo sub)>f`, `echo "a>b"` | redirection works without spaces; quoted `>` inside a word is not a redirection |
| 2 | `echo '>'`, `echo '<' '>>'`, `(echo x)> ">"`, `cat < '>'`, `cat < ?` | quoted operators are plain words, a file literally named `>` can be written and read, and a glob match named `>` stays a word |
| 3 | `sort < txt/phrases.txt > out.txt` | input and output together |
| 4 | `sort > out.txt < txt/phrases.txt` | same, in reverse order |
| 5 | `head -n 3 < txt/phrases.txt >> out.txt` | input and append together |
| 6 | `sort<txt/phrases.txt>out.txt` | combined, with no spaces |
| 7 | `cat < a.txt < b.txt` and `echo hi > a.txt > b.txt` | two of the same direction rejected |

---

# Job Control (`test_job_control.py`)

These tests run `s3` in a pseudo-terminal and check which process group owns the terminal (`tcgetpgrp`), so they confirm the terminal is really handed to the job and back to the shell.

## Background Jobs, `jobs`, `fg` & `bg` (5)

| # | Test | Checks |
|---|---|---|
| 1 | `sh -c "...; exec sleep 30" \| cat &`, then `fg %N`, Ctrl+Z, `bg`, `fg`, Ctrl+C | background pipeline prints `[N] pgid`; `fg %N` gives it the terminal; Ctrl+Z prints `[N] Stopped` and returns the prompt; `bg` prints `[N] Running`; `fg` then Ctrl+C ends the whole pipeline and the shell takes the terminal back |
| 2 | `(cat) &`, then `fg` and type a line | a subshell brought to the foreground can read from the terminal; Ctrl+D ends it and it is cleaned up |
| 3 | `true &` | a finished background job is reaped at the prompt and disappears from `jobs` |
| 4 | Script with `echo "a & b"`, `(cat) < input.txt \| wc -c`, and `(sleep 0.25 ; printf done) \| cat > result.txt & jobs; echo job_listed; fg` | quoted `&` stays literal, background jobs work without a terminal, `jobs` prints in command order, and `fg` waits for the pipeline to write the output file |
| 5 | `jobs` with several running and stopped jobs | shows job numbers, markers, states, and command text, and updates after `bg` and `fg` |
