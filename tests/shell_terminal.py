import fcntl
import os
from pathlib import Path
import pty
import re
import select
import signal
import struct
import termios
import time

SHELL = str(Path(os.environ.get("S3", "./build/s3")).resolve())


class Terminal:
    def __init__(self, directory):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 160, 0, 0))
            os.chdir(directory)
            os.environ["TERM"] = "xterm"
            os.environ["INPUTRC"] = "/dev/null"
            os.execv(SHELL, [SHELL])
        self.buffer = b""
        self.reaped = False
        self.expect(b"s3]$ ")

    def send(self, data):
        os.write(self.fd, data)

    def drain(self, timeout=0):
        if select.select([self.fd], [], [], timeout)[0]:
            try:
                data = os.read(self.fd, 65536)
            except OSError:
                return False
            if not data:
                return False
            self.buffer += data
            # render readline control sequences instead of treating them as text
            self.buffer = re.sub(rb"\x1b\[[0-?]*[ -/]*[@-~]", b"", self.buffer)
            self.buffer = self.buffer.replace(b"\r\n\r", b"\r\n")
        return True

    def expect(self, marker, timeout=5):
        deadline = time.monotonic() + timeout
        while marker not in self.buffer:
            remaining = deadline - time.monotonic()
            assert remaining > 0, ("terminal timeout", marker, self.buffer)
            assert self.drain(min(remaining, 0.1)), ("terminal closed", self.buffer)
        end = self.buffer.index(marker) + len(marker)
        output, self.buffer = self.buffer[:end], self.buffer[end:]
        return output

    def command(self, command):
        self.send(command.encode() + b"\n")
        return self.expect(b"s3]$ ")

    def wait_for(self, predicate, timeout=5):
        deadline = time.monotonic() + timeout
        while not predicate():
            assert time.monotonic() < deadline, ("condition timeout", self.buffer)
            self.drain(0.02)

    def check_alive(self):
        self.send(b"echo ALIVE\n")
        self.expect(b"\r\nALIVE\r\n")
        self.expect(b"s3]$ ")

    def close(self):
        try:
            try:
                self.send(b"exit 0\n")
            except OSError:
                pass
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                pid, status = os.waitpid(self.pid, os.WNOHANG)
                if pid:
                    self.reaped = True
                    assert os.waitstatus_to_exitcode(status) == 0, status
                    return
                self.drain(0.02)
            raise AssertionError(("shell did not exit", self.buffer))
        finally:
            if not self.reaped:
                # kill only the process groups belonging to this test terminal
                try:
                    foreground = os.tcgetpgrp(self.fd)
                    if foreground > 1 and foreground != os.getpgrp():
                        os.killpg(foreground, signal.SIGKILL)
                except (OSError, ProcessLookupError):
                    pass
                try:
                    os.kill(self.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                try:
                    os.waitpid(self.pid, 0)
                except ChildProcessError:
                    pass
            os.close(self.fd)
