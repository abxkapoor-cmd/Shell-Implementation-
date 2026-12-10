# s3 shell

ELEC50014 Software Systems, Assignment 1

Abhi Kapoor (02694878) and Ansh Shetty (02657960)

A shell written in C. It runs commands, redirects input and output, connects
commands with pipes, and supports batches and nested subshells.

The [assignment brief](https://sarimbaig01.github.io/elec50014/Docs/Assignment1.html)
asks for a README describing the implemented features and extensions. Both are
listed below, with commands to try.

## 1. Install the tools

You need Git, a C compiler, CMake 3.16 or newer, GNU Readline, Python 3 and Bash.
Python and Bash are used by the tests.

**macOS**

Install Apple's command line tools with `xcode-select --install` if you do not
already have them. Install [Homebrew](https://brew.sh/) if needed, then run:

```sh
brew install cmake readline python
```

**Ubuntu / Debian**

```sh
sudo apt-get update
sudo apt-get install git build-essential cmake libreadline-dev python3 bash
```

## 2. Download, build and test

Run these in your normal terminal:

```sh
git clone https://github.com/abxkapoor-cmd/Shell-Implementation-.git
cd Shell-Implementation-
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

CTest runs five test suites. A passing run ends with `100% tests passed`.
If it reports no tests, install Python 3 and run the CMake configure command again.
If configuration cannot find Readline, check that the dependency above is installed.

These are our project tests, not the lecturer's marking tests. They compare output
and files with Bash, and test interactive behaviour through a pseudo-terminal.
GitHub Actions runs the same suites on Ubuntu and macOS.

You can also run them with `./tests/run_tests.sh`.

## 3. Start the shell

```sh
./build/s3
```

The prompt shows your current folder, for example `[/home/user/s3 s3]$`.
Commands entered here are handled by s3. Type `exit`, or press Ctrl+D on an empty
line, to return to your normal terminal.

To run a single command without opening the prompt, use:

```sh
./build/s3 -c 'echo hello | cat'
```

## 4. Try the core features

Start s3 from the repository folder. Enter each line separately:

```sh
pwd
cat txt/phrases.txt | sort | head -n 5
echo first ; echo second
(cd /tmp ; pwd) ; pwd
(echo outer ; (echo inner))
```

The pipeline prints five sorted lines from the supplied file. The batch prints
`first` followed by `second`. The subshell changes to `/tmp` only inside the
parentheses; the following `pwd` still shows your original folder. The last
command demonstrates nesting.

You can also use:

- `< file` to read input, `> file` to create or overwrite output, and `>> file` to append.
- `cd folder`, `cd ..`, `cd` for home, and `cd -` for the previous folder.
- Quotes and backslashes for spaces or literal operators, such as `echo "a | b"`.
- Redirection on a whole group, such as `(echo hello) > output.txt`.

## 5. Extensions

Use a separate folder for these examples. Inside s3, run:

```sh
mkdir -p demo
cd demo
printf 'pear\napple\n' > fruit.txt
```

| Extension | What it does | Example inside s3 |
| --- | --- | --- |
| Combined redirection | Reads from one file and writes to another in the same command | `sort < fruit.txt > sorted.txt` |
| Repeated redirection | Applies redirects from left to right | `echo hello > first.txt > second.txt` |
| Error redirection | Sends errors to a file; `2>>` appends them | `ls missing-file 2> errors.txt` |
| Stream duplication | Makes errors use the current output destination | `ls missing-file > combined.txt 2>&1` |
| Conditional commands | `&&` continues after success; `||` continues after failure | `cat missing-file || echo "could not open file"` |
| Globbing | Expands `*`, `?` and `[ab]` patterns to matching filenames | `printf '%s\n' *.txt` |
| Background jobs | Runs a command or pipeline without waiting at the prompt | `sleep 30 &` |
| Job control | Lists, stops, resumes and waits for jobs | `jobs`, `fg %1`, `bg %1`, `wait %1` |
| History | Up-arrow recalls commands; `history` lists them | `history` |
| Tab completion | Completes command names and filenames | Type `histo`, then press Tab |

After `sort < fruit.txt > sorted.txt`, `cat sorted.txt` should print `apple` then
`pear`, on separate lines. Repeated output redirection creates both files, but
only the last one receives the output.

Quoted or escaped wildcards stay literal: `printf '%s\n' '*.txt'` prints `*.txt`.
A pattern with no matches also stays literal. Hidden files need a leading dot in
the pattern.

Redirect order matters. `> combined.txt 2>&1` sends output and errors to the file.
`2>&1 > output.txt` leaves errors going to the original output destination.

A conditional chain is evaluated left to right. A skipped command does not create
its redirect files. A whole chain can also run in the background, for example
`sleep 1 && echo done &`.

### Try job control

Enter these separately inside s3:

```sh
sleep 120 &
jobs
fg
```

Press Ctrl+Z to stop the foreground job. Then enter `bg` to resume it in the
background, followed by `fg` to bring it back. Press Ctrl+C to stop it.
The shell should stay open throughout.

`fg` and `bg` select the most recent active job unless you supply a job ID such as
`%1`. `wait` waits for all background jobs; `wait %1` waits for one. Exiting s3
stops and collects any jobs still owned by the shell.

### History, signals and exit codes

History keeps up to 500 entries across sessions in `.s3_history`, in the folder
where s3 started. Before launching s3, set `S3_HISTORY_FILE` in your normal terminal
to choose another file. Set it to an empty string to disable saving history.
GNU Readline provides the editing, history and completion support.

Ctrl+C clears partially typed input or interrupts a foreground job. Ctrl+Z stops
a foreground job, including a pipeline. The shell retains control of the prompt.

External exit codes are preserved. A pipeline returns its last command's status.
`exit N` returns the requested status; plain `exit` uses the previous status.

## Limits

- A command line can contain at most 1023 bytes, excluding its final newline.
- A simple command can have up to 127 words before wildcard expansion, including
  the program name. Wildcard expansion is capped at 8192 arguments.
- Pipelines and subshell nesting are bounded by the input limit and system resources.
- Variables such as `$HOME` and `$?`, tilde expansion, command substitution,
  here-documents, multi-line quotes, loops and `if` statements are not supported.
- Descriptor redirection supports standard streams `0`, `1` and `2`. Arbitrary
  descriptor numbers, descriptor closing with `>&-`, and the shorthand `&>` are
  not supported.
- `fg`, `bg` and `wait` operate on jobs owned by the main shell. `wait` takes job
  IDs, rather than arbitrary process IDs.

## Contributions

Abhi set up the repository, build and initial CI, implemented basic commands,
batches and subshells, and added their tests. Ansh implemented redirection, `cd`,
pipelines, Mac compatibility fixes, input and signal handling, the extensions,
and their tests. We discussed the concepts and reviewed each other's code.
