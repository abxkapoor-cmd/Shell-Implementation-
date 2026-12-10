import os
from pathlib import Path
import re
import signal
import tempfile
import time

from shell_terminal import Terminal

passed = 0


def gone(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    return False


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "completion space.txt").write_text("FILE_COMPLETE_CONTENT\n")
    (root / "subdirectory").mkdir()
    program = root / "s3_completion_probe"
    program.write_text("#!/bin/sh\nprintf 'COMMAND_COMPLETE_CONTENT\\n'\n")
    program.chmod(0o755)
    # use a reader that retries EINTR since macOS cat does not after SIGTTIN
    reader = root / "tty-reader"
    reader.write_text(
        "#!" + os.sys.executable + "\n"
        "import sys\n"
        "for line in sys.stdin:\n"
        "    print('READ:' + line.rstrip('\\n'), flush=True)\n"
    )
    reader.chmod(0o755)
    old_path = os.environ.get("PATH", "")
    os.environ["PATH"] = directory + os.pathsep + old_path
    terminal = Terminal(directory)
    closed = False
    try:
        output = terminal.command("sleep 30 &")
        match = re.search(rb"\[(\d+)\] (\d+)", output)
        assert match, output
        job_id = match.group(1).decode()
        output = terminal.command("jobs")
        assert b"Running" in output and b"sleep 30" in output, output
        passed += 1

        terminal.send(f"fg %{job_id} < /dev/null > fg-output\n".encode())
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x1a")
        output = terminal.expect(b"s3]$ ")
        assert b"Stopped" in output, output
        assert b"Stopped" in terminal.command("jobs")
        passed += 1

        output = terminal.command(f"bg %{job_id}")
        assert b"&" in output, output
        assert b"Running" in terminal.command("jobs")
        passed += 1

        terminal.send(f"fg %{job_id}\n".encode())
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x03")
        terminal.expect(b"s3]$ ")
        assert b"Running" not in terminal.command("jobs")
        terminal.check_alive()
        passed += 1

        terminal.send(b"sh -c 'echo PIPE_READY; exec sleep 30' | cat\n")
        terminal.expect(b"\r\nPIPE_READY\r\n")
        terminal.send(b"\x1a")
        output = terminal.expect(b"s3]$ ")
        assert b"Stopped" in output, output
        assert b"Stopped" in terminal.command("jobs")
        passed += 1

        terminal.command("bg")
        assert b"Running" in terminal.command("jobs")
        terminal.send(b"fg\n")
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x03")
        terminal.expect(b"s3]$ ")
        terminal.check_alive()
        passed += 1

        terminal.command("./tty-reader &")
        deadline = time.monotonic() + 3
        while True:
            output = terminal.command("jobs")
            if b"Stopped" in output:
                break
            assert time.monotonic() < deadline, output
            time.sleep(0.05)
        passed += 1

        terminal.send(b"fg\n")
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"FROM_CAT\n")
        terminal.expect(b"\r\nREAD:FROM_CAT\r\n")
        terminal.send(b"\x04")
        terminal.expect(b"s3]$ ")
        terminal.check_alive()
        passed += 1

        terminal.command("sh -c 'echo $$ > bg-pid; sleep 0.1' &")
        pid_file = root / "bg-pid"
        terminal.wait_for(pid_file.exists)
        child_pid = int(pid_file.read_text())
        terminal.wait_for(lambda: gone(child_pid))
        passed += 1

        terminal.command("echo HISTORY_MARKER")
        terminal.send(b"\x1b[A\n")
        terminal.expect(b"\r\nHISTORY_MARKER\r\n")
        terminal.expect(b"s3]$ ")
        assert b"HISTORY_MARKER" in terminal.command("history")
        passed += 1

        terminal.send(b"histo\t\n")
        output = terminal.expect(b"s3]$ ")
        assert b"HISTORY_MARKER" in output, output
        passed += 1

        terminal.send(b"s3_completion_p\t")
        terminal.expect(b"s3_completion_probe ")
        terminal.send(b"\n")
        terminal.expect(b"\r\nCOMMAND_COMPLETE_CONTENT\r\n")
        terminal.expect(b"s3]$ ")
        passed += 1

        terminal.send(b"cat complet\t\n")
        terminal.expect(b"\r\nFILE_COMPLETE_CONTENT\r\n")
        terminal.expect(b"s3]$ ")
        passed += 1

        terminal.send(b"cd subdire\t\n")
        terminal.expect(b"s3]$ ")
        output = terminal.command("pwd")
        assert str((root / "subdirectory").resolve()).encode() in output, output
        terminal.command("cd ..")
        passed += 1

        terminal.command("sh -c 'echo $$ > remaining-pid; exec sleep 30' &")
        remaining = root / "remaining-pid"
        terminal.wait_for(remaining.exists)
        remaining_pid = int(remaining.read_text())
        terminal.send(b"fg\n")
        terminal.wait_for(lambda: os.tcgetpgrp(terminal.fd) != terminal.pid)
        terminal.send(b"\x1a")
        terminal.expect(b"s3]$ ")
        terminal.close()
        closed = True
        assert gone(remaining_pid), "stopped job survived shell exit"
        passed += 1

        history = root / ".s3_history"
        assert history.exists() and "echo HISTORY_MARKER" in history.read_text()
        resumed = Terminal(directory)
        try:
            assert b"HISTORY_MARKER" in resumed.command("history")
        finally:
            resumed.close()
        passed += 1
    finally:
        os.environ["PATH"] = old_path
        if not closed:
            terminal.close()

print(f"{passed} job control and interactive checks passed")
