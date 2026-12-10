import os
from pathlib import Path
import subprocess
import tempfile

from shell_terminal import Terminal

SHELL = str(Path(os.environ.get("S3", "./build/s3")).resolve())
passed = 0


def normalise(data, directory):
    return data.replace(str(directory).encode(), b"<cwd>").replace(b"/private<cwd>", b"<cwd>")


def run_case(program, command):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        (root / "sub").mkdir()
        (root / "input").write_text("INPUT\n")
        env = dict(os.environ, LC_ALL="C")
        result = subprocess.run([program, "-c", command], cwd=root, env=env,
                                capture_output=True, timeout=5)
        files = {}
        for path in root.rglob("*"):
            if path.is_file():
                files[str(path.relative_to(root))] = normalise(path.read_bytes(), root)
        return (result.returncode, normalise(result.stdout, root),
                normalise(result.stderr, root), files)


# compare all streams the status and created files with bash
commands = [
    "true && echo yes",
    "false && echo skipped",
    "false || echo recovered",
    "true || echo skipped",
    "false && echo skipped || echo recovered",
    "true || echo skipped && echo runs",
    "false || true && echo runs",
    "true && false || echo recovered",
    "false && true || false && echo skipped",
    "false || false || echo recovered",
    "true && true && echo runs",
    "false || true ; false",
    "false && echo skipped ; echo next",
    "true || echo skipped ; echo next",
    "false && echo skipped ; false || echo next",
    "echo hi | cat && echo pipeline-success",
    "true | false && echo skipped || echo pipeline-failed",
    "false | true && echo pipeline-success",
    "(false || echo recovered) && echo parent",
    "(false && echo skipped) || echo parent",
    "((false || true) && echo nested) | cat",
    "true && cd sub ; pwd",
    "false && cd sub ; pwd",
    "true || cd sub ; pwd",
    "(true && cd sub ; pwd) ; pwd",
    "false && exit 7 ; echo survived",
    "true || exit 7 ; echo survived",
    "true && exit 7 ; echo skipped",
    "false || exit 9 ; echo skipped",
    "false && echo skipped > unwanted ; echo next",
    "true || echo skipped > unwanted ; echo next",
    "false && echo skipped > missing/out ; echo next",
    "true || echo skipped > missing/out ; echo next",
    "false && echo skipped > * ; echo next",
    "echo 'a && b || c' ; echo a\\&\\&b",
    "printf '%s\\n' '2>literal' '2>&1' '||' '&&'",
    "echo hello 1>out ; cat out",
    "cat 0<input 1>out ; cat out",
    "sh -c 'printf OUT; printf ERR >&2' 2>errors",
    "sh -c 'printf OUT; printf ERR >&2' 1>output 2>errors",
    "sh -c 'printf OUT; printf ERR >&2' >combined 2>&1",
    "sh -c 'printf OUT; printf ERR >&2' 2>&1 >output",
    "sh -c 'printf OUT; printf ERR >&2' 2>&1>output",
    "sh -c 'printf OUT; printf ERR >&2' 2>>errors ; sh -c 'printf MORE >&2' 2>>errors",
    "sh -c 'printf OUT; printf ERR >&2' 2>first 2>second",
    "sh -c 'printf OUT; printf ERR >&2' 2>errors 1>&2",
    "echo hello 1>&2",
    "echo hello >&2",
    "echo hello 2>&'01'",
    "echo hello 2 >output ; cat output",
    "echo hello '2'>output ; cat output",
    "echo hello \\2>output ; cat output",
    "sh -c 'printf ERR >&2' 2>\"errors with spaces\"",
    "sh -c 'printf ERR >&2' 2>input? ; cat 'input?'",
    "echo '2>quoted' 2>errors",
    "sh -c 'printf OUT; printf ERR >&2' 2>&1 | cat",
    "sh -c 'printf OUT; printf ERR >&2' 2>errors | cat >output",
    "(sh -c 'printf OUT; printf ERR >&2') >combined 2>&1",
    "(sh -c 'printf ERR >&2') 2>errors ; cat errors",
    "((sh -c 'printf ERR >&2') 2>&1) | cat",
    "true && echo runs >output 2>&1 ; cat output",
    "false || sh -c 'printf ERR >&2' 2>errors ; cat errors",
    "sh -c 'printf ERR >&2; exit 7' 2>errors || echo recovered",
    "cd sub 2>errors ; pwd",
    "cd sub 1>&2 ; echo restored",
    "history >output 2>&1 ; echo restored",
    "exit 7 2>errors",
    "exit 7 2>&1",
    "cat 0<&0 <input",
    "cat <input 0<&0",
    "sleep 0.02 && echo background >result & wait ; cat result",
    "false && echo skipped >unwanted & wait ; echo done",
    "false || echo background >result & wait ; cat result",
    "true || echo skipped >unwanted & wait ; echo done",
    "sleep 0.02 | cat && echo background >result & wait ; cat result",
    "true && cd sub & wait ; pwd",
    "(true && echo nested >result) & wait ; cat result",
    "sh -c 'printf ERR >&2' 2>errors & wait ; cat errors",
]

for command in commands:
    expected = run_case("bash", command)
    actual = run_case(SHELL, command)
    assert actual == expected, (command, actual, expected)
    passed += 1


# invalid syntax must not run earlier commands or create redirect files
for command in [
    "echo should-not-run &&",
    "echo should-not-run ||",
    "&& echo skipped",
    "|| echo skipped",
    "echo should-not-run && || echo skipped",
    "echo should-not-run || && echo skipped",
    "echo should-not-run && ; echo skipped",
    "echo should-not-run && & echo skipped",
    "echo should-not-run || )",
    "echo should-not-run 2>",
    "echo should-not-run 2>&",
    "echo should-not-run 2>&x",
    "echo should-not-run 2>&3",
    "echo should-not-run 3>output",
    "echo should-not-run 999999999999999999999>output",
    "echo should-not-run >2>output",
]:
    status, output, errors, files = run_case(SHELL, command)
    assert status == 2 and not output and errors, (command, status, output, errors)
    assert set(files) == {"input"}, (command, files)
    passed += 1


# builtin errors must use the redirect and stderr must be restored afterwards
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    command = "cd missing 2>errors || echo recovered ; sh -c 'printf RESTORED >&2'"
    result = subprocess.run([SHELL, "-c", command], cwd=root, capture_output=True, timeout=5)
    assert result.returncode == 0 and result.stdout == b"recovered\n", result
    assert result.stderr == b"RESTORED" and (root / "errors").read_bytes(), result
    passed += 1

    result = subprocess.run([SHELL, "-c", "cd missing >combined 2>&1 || echo recovered"],
                            cwd=root, capture_output=True, timeout=5)
    assert result.stdout == b"recovered\n" and not result.stderr, result
    assert (root / "combined").read_bytes(), result
    passed += 1


# failed redirects must trigger the failure branch and leave the shell folder alone
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "sub").mkdir()
    result = subprocess.run([SHELL, "-c", "cd sub 2>missing/errors || pwd"],
                            cwd=root, capture_output=True, timeout=5)
    assert result.returncode == 0 and result.stderr, result
    assert result.stdout.strip() == str(root.resolve()).encode(), result
    passed += 1


# ctrl c cancels the whole chain and background chains remain real jobs
with tempfile.TemporaryDirectory() as directory:
    terminal = Terminal(directory)
    try:
        terminal.send(b"sh -c 'echo CHAIN_READY; exec sleep 30' && echo SHOULD_NOT_RUN || echo SHOULD_NOT_RUN\n")
        terminal.expect(b"\r\nCHAIN_READY\r\n")
        terminal.send(b"\x03")
        output = terminal.expect(b"s3]$ ")
        assert b"\r\nSHOULD_NOT_RUN\r\n" not in output, output
        terminal.check_alive()
        passed += 1

        terminal.command("sleep 30 && echo SHOULD_NOT_RUN &")
        output = terminal.command("jobs")
        assert b"Running" in output and b"sleep 30 && echo SHOULD_NOT_RUN" in output, output
        terminal.send(b"fg\n")
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x1a")
        assert b"Stopped" in terminal.expect(b"s3]$ ")
        terminal.command("bg")
        output = terminal.command("jobs")
        assert b"Running" in output, output
        terminal.send(b"fg\n")
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x03")
        output = terminal.expect(b"s3]$ ")
        assert b"\r\nSHOULD_NOT_RUN\r\n" not in output, output
        terminal.check_alive()
        passed += 1

        # repeated stop/resume must not finish a chain or run its success branch
        terminal.command("sleep 30 && echo SHOULD_NOT_RUN &")
        for _ in range(8):
            terminal.send(b"fg\n")
            terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
            terminal.send(b"\x1a")
            output = terminal.expect(b"s3]$ ")
            assert b"Stopped" in output, output
            terminal.command("bg")
            output = terminal.command("jobs")
            assert b"Running" in output, output
        terminal.send(b"fg\n")
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x03")
        output = terminal.expect(b"s3]$ ")
        assert b"\r\nSHOULD_NOT_RUN\r\n" not in output, output
        terminal.check_alive()
        passed += 1
    finally:
        terminal.close()

print(f"{passed} conditional and stream redirection checks passed")
