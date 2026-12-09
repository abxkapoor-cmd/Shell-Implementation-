# Shell-Implementation

ELEC50014 Software Systems — Assignment 1

Abhi Kapoor - 02694878
Ansh Shetty - 02657960

A shell written in C supporting external commands, redirection, pipelines of any
length, batched commands and subshells nested to any depth, together with job
control, globbing, history and tab completion.
## Features implemented

| Section             | Completed | Verified behaviour                                                                                                                                                        |
| ------------------- | --------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1. Basic commands   | Fully     | The shell runs any normal program and passes arguments; an unknown command reports an error and leaves the shell running                                                  |
| 2. Redirection      | Fully     | `>` sends output to a file <br>`>>` adds to end of a file <br>`<` reads from a file<br>(Extra: Input and Output can be combined in one command)                           |
| 3. `cd`             | Fully     | `cd` takes you home<br>`.` for here<br>`..` for up one<br>`cd -` for wherever you were before                                                                             |
| 4. Pipes            | Fully     | Pipelines of any length, redirection at either end, and a middle command redirecting to a file, which breaks the stream at that point as the statement describes          |
| 5. Batched commands | Fully     | `;` puts several commands on one line and runs them one after another. A failure in one does not stop the rest                                                            |
| 6. Subshells        | Fully     | Brackets run commands in a separate shell. `cd` and other state changes inside a subshell do not affect the parent; a subshell works inside a pipeline and inside a batch |
| 7. Nested subshells | Fully     | Nesting to any depth, including nested subshells inside a pipeline; brackets inside brackets                                                                              |

Built-ins: `cd`, `exit`, `jobs`, `fg`, `bg`, `wait`, `history`.

## Stretch features implemented

The statement proposes six enhancements in section 8. All six are implemented,
to the extent described here.

**Globbing — full.** `*`, `?` and `[...]` character classes expand to matching
filenames, in any argument position. A pattern with no matches is left literal,
matching the default behaviour of bash. A quoted wildcard stays literal.

**Foreground and background job control — full.** `&` runs a pipeline in the
background and prints its job number and process id. `jobs` lists jobs with
their status, `fg` brings a job to the foreground, `bg` resumes a stopped job in
the background, and `wait` blocks until a job finishes. Ctrl+Z suspends the
foreground job, which then appears as `Stopped` in `jobs` and can be resumed
with `bg` or `fg`. Each pipeline becomes one job in its own process group, and
the shell hands the terminal to a foreground job and takes it back afterwards.

**Input and output redirection in the same command line — full.** Covered above.

**Command history — full.** History is kept across sessions in `.s3_history`,
navigable with the arrow keys, and listed with numbering by the `history`
builtin.

**Tab completion — full.** Completes filenames, the shell's own builtins, and
executables found on `PATH`.

**Custom prompt — full.** The prompt shows the current working directory and
updates as it changes: `[/home/user/projects s3]$`.

Beyond the proposals in the statement:

**Conditional chaining — full.** `&&` runs the next pipeline only if the
previous one succeeded, `||` only if it failed.

**Stderr redirection and descriptor duplication — full.** `2> file`, and
duplication forms such as `2>&1`.

**Quoting and escapes — full.** Single and double quotes group words containing
spaces, and backslash escapes work both inside double quotes and outside them.

**Signal handling — full.** Ctrl+C at the prompt abandons the current line and
redraws the prompt; Ctrl+C during a command interrupts that command and leaves
the shell running.

**Diagnostics.** Malformed input is rejected with a specific message rather than
misbehaving: `unmatched quote`, `unterminated subshell`, `unexpected operator`,
`empty subshell`, `missing command`, `expected a filename after redirection`,
`command line too long`, `unfinished escape`.

Not implemented: tee-like routing of a stream to several destinations, variable
expansion (`$HOME`, `$?`), `~` expansion, and scripting constructs such as `if`
and loops.

## Design

The code is split by responsibility rather than by the order things happen:

| File | Contents |
|---|---|
| `s3main.c` | argument handling and the read-and-run loop |
| `parser.c` | tokeniser and parser, producing the tree below |
| `s3.c` | execution: builtins, redirection, pipelines, subshells |
| `jobs.c` | job list, process groups, terminal handover, child signals |
| `input.c` | prompt, readline setup, history, tab completion |

### Parsing

The command line is parsed into a tree before anything runs, rather than being
re-scanned at each stage:

```
script        -> chains separated by ;
command_chain -> pipelines joined by && or ||
pipeline      -> commands joined by |
command       -> words and redirections, or a nested script for a subshell
word          -> text and glob pattern
```

The design decision that matters most is the last line of that tree. **A
subshell is a `command` whose `group` field points to another `script`.** Because
a script contains chains, which contain pipelines, which contain commands, which
may again be groups, nesting to any depth falls out of the structure rather than
needing a special case per level. Section 7 of the statement therefore required
no extra parsing machinery beyond tracking the depth of parentheses while
tokenising.

Each `word` stores both its literal `text` and a `pattern`. This is what allows
quoted wildcards to stay literal: the quoting is resolved while tokenising, and
the pattern records which characters were quoted, so glob expansion later knows
which `*` the user meant as a wildcard and which as a character.

### Execution

`execute_pipeline` creates the pipes in the parent, forks once per command, and
applies redirections in each child between `fork` and `execvp`, so a child's
descriptor changes can never affect the shell. This is also what makes a middle
command's `>` break the pipeline's stream naturally: that child's stdout is
pointed at the file instead of the pipe, and the next command simply reads from
a pipe nobody writes to.

Builtins run in the parent process, because `cd` and `exit` have to change the
shell's own state. A single foreground builtin therefore bypasses forking
entirely, which is checked before the pipeline is launched.

### Job control

Each pipeline becomes one job holding every process in it, so a signal can be
sent to the whole pipeline through its process group. The shell passes terminal
ownership to a foreground job with `tcsetpgrp` and reclaims it when the job
finishes or stops, saving that job's terminal modes so a suspended job resumes
with the settings it had.

Signal handlers do no work. They set `volatile sig_atomic_t` flags in
`shell_state`, and ordinary code checks those flags at safe points. This avoids
calling non-reentrant functions from a handler, which is the usual source of
bugs in shells that print or free memory inside one.

`shell_state` holds the flags shared between the three subsystems — whether the
shell is interactive, whether it is a subshell, the last exit status, the
terminal descriptor and the process group — so the input, execution and job code
do not need to know about each other.

### Subshell invocation

The shell accepts a command line as an argument (`./s3 "echo a ; pwd"` or
`./s3 -c "..."`), which is how it runs a subshell: fork, then `execvp` the shell
binary with the group's text. This is why `main` handles `argc` and `argv`, as
section 6 of the statement requires.

## Evaluation

Five test suites under `tests/`, registered with ctest:

| Suite | Covers |
|---|---|
| `test_shell.py` | basic commands, redirection, `cd`, pipelines, batches, subshells |
| `test_control_and_redirection.py` | conditional chaining and redirection combinations |
| `test_extensions.py` | globbing, history, completion |
| `test_job_control.py` | `&`, `jobs`, `fg`, `bg`, `wait`, Ctrl+Z |
| `test_interrupts.py` | Ctrl+C at the prompt and during a command |

```bash
ctest --test-dir build --output-on-failure
```

The suites drive the shell through a pseudo-terminal rather than piping into
stdin, so they exercise the real interactive path including readline, job control
and terminal handover. Testing job control any other way is not possible, since
`tcsetpgrp` and suspension only mean anything with a controlling terminal.

GitHub Actions builds and runs every suite on Ubuntu and macOS on each push.

The shell has also been built and exercised under AddressSanitizer and
UndefinedBehaviorSanitizer with no errors reported:

```bash
cmake -S . -B build_asan -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_C_FLAGS="-fsanitize=address,undefined -g" \
      -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build_asan
ctest --test-dir build_asan --output-on-failure
```

One sanitizer report is worth explaining, in case it is encountered. Typing a
line longer than 1024 characters at the interactive prompt under AddressSanitizer
reports a heap read inside libreadline's `rl_redisplay`. That is in the library,
not in this shell: the line is rejected with `command line too long`, and the
same input through the non-interactive path, which does not use readline, is
clean.

## Build and run

GNU Readline is required, for line editing, history and completion:

```bash
sudo apt-get install libreadline-dev     # Linux
brew install readline                    # macOS
```

With CMake, which also registers the tests:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
./build/s3
```

Or directly:

```bash
gcc *.c -o s3 -lreadline
./s3
```

The build is warning-free under `-Wall -Wextra -Wpedantic`.

## Individual contributions
Despite us splitting up the workload, we discussed all of the concepts together and our implementations. The below simply corresponds to the commits of each person.
**Abhi Kapoor**
- Set up the repo, the CMake build and the GitHub Actions check
- Running basic commands (`launch_program` and `child`)
- Batched commands with `;`
- Subshells, and nesting them to any depth
- Fixed subshells not working inside pipelines
- Tests for batches, subshells and nesting

**Ansh Shetty**
- Redirection: `>`, `>>` and `<`
- `cd`, including `cd -` and showing the current folder in the prompt
- Pipelines of any length, and redirection inside them
- Made subshells work on macOS as well as Linux
- Ctrl+C handling, and rejecting commands that are too long
- The extensions: Readline, history, tab completion, globbing, job control, `2>`, `&&` and `||`
- Tests for the extensions and job control

## Additional information

- A command line is limited to 1024 characters and 128 arguments
  (`MAX_LINE`, `MAX_ARGS`).
- An unmatched glob pattern is passed through literally rather than treated as
  an error, which is the default behaviour of bash.
- `txt/phrases.txt` is included for the test commands given in the assignment
  statement.
