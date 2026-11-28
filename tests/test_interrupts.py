"""Send terminal-generated Ctrl+C to the shell and its foreground commands."""
import os
from pathlib import Path
import pty
import select
import signal
import subprocess
import tempfile
import time

shell = str(Path(os.environ.get('S3', './build/s3')).resolve())


class Terminal:
    def __init__(self, directory):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.chdir(directory)
            os.execv(shell, [shell])
        self.buffer = b''
        self.expect(b's3]$ ')

    def send(self, data):
        os.write(self.fd, data)

    def expect(self, marker, timeout=5):
        deadline = time.monotonic() + timeout
        while marker not in self.buffer:
            remaining = deadline - time.monotonic()
            assert remaining > 0, ('terminal timeout', marker, self.buffer)
            if select.select([self.fd], [], [], remaining)[0]:
                try:
                    data = os.read(self.fd, 65536)
                except OSError as error:
                    raise AssertionError(('shell terminal closed', self.buffer)) from error
                assert data, ('shell terminal closed', self.buffer)
                self.buffer += data
        end = self.buffer.index(marker) + len(marker)
        output, self.buffer = self.buffer[:end], self.buffer[end:]
        return output

    def check_alive(self):
        self.send(b'echo ALIVE\n')
        self.expect(b'\r\nALIVE\r\n')
        self.expect(b's3]$ ')

    def close(self):
        try:
            self.send(b'exit\n')
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                pid, status = os.waitpid(self.pid, os.WNOHANG)
                if pid:
                    assert os.waitstatus_to_exitcode(status) == 0, status
                    return
                time.sleep(0.02)
            raise AssertionError('shell did not exit')
        finally:
            # Reap anything left behind when an assertion fails.
            try:
                os.killpg(self.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            try:
                os.waitpid(self.pid, 0)
            except ChildProcessError:
                pass
            os.close(self.fd)


passed = 0
with tempfile.TemporaryDirectory() as directory:
    terminal = Terminal(directory)
    try:
        # Idle interrupts and interrupted partial input must both return a prompt.
        for partial in [b'', b'echo CANCELED_TAIL']:
            terminal.send(partial)
            time.sleep(0.05)
            terminal.send(b'\x03')
            output = terminal.expect(b's3]$ ')
            assert b'\r\nCANCELED_TAIL\r\n' not in output, output
            terminal.check_alive()
            passed += 1

        commands = [
            'echo READY ; sleep 30 ; echo CANCELED_TAIL',
            'echo READY ; sleep 30 | cat ; echo CANCELED_TAIL',
            '(echo READY ; sleep 30 ; echo CANCELED_TAIL) | cat',
            '( (echo READY ; sleep 30 ; echo CANCELED_TAIL) )',
            'echo READY ; cat',  # a program blocked reading terminal input
        ]
        for command in commands:
            terminal.send(command.encode() + b'\n')
            terminal.expect(b'\r\nREADY\r\n')
            time.sleep(0.1)
            terminal.send(b'\x03')
            output = terminal.expect(b's3]$ ')
            assert b'\r\nCANCELED_TAIL\r\n' not in output, output
            terminal.check_alive()
            passed += 1

        # Signal handling must not write a newline into a redirected group's file.
        target = Path(directory, 'group-output')
        terminal.send(b'(echo READY ; sleep 30 ; echo CANCELED_TAIL) > group-output\n')
        deadline = time.monotonic() + 5
        while not target.exists() or target.read_bytes() != b'READY\n':
            assert time.monotonic() < deadline, 'group did not start'
            time.sleep(0.02)
        time.sleep(0.1)
        terminal.send(b'\x03')
        terminal.expect(b's3]$ ')
        assert target.read_bytes() == b'READY\n', target.read_bytes()
        terminal.check_alive()
        passed += 1

        # The interrupted child must be gone before another prompt is displayed.
        pid_file = Path(directory, 'child-pid')
        terminal.send(b"sh -c 'echo $$ > child-pid; echo READY; exec sleep 30'\n")
        terminal.expect(b'\r\nREADY\r\n')
        time.sleep(0.1)
        terminal.send(b'\x03')
        terminal.expect(b's3]$ ')
        child_pid = int(pid_file.read_text())
        try:
            os.kill(child_pid, 0)
        except ProcessLookupError:
            pass
        else:
            raise AssertionError('interrupted child was not reaped')
        terminal.check_alive()
        passed += 1
    finally:
        terminal.close()

# Noninteractive command execution keeps the normal SIGINT behavior.
p = subprocess.Popen([shell, 'sleep 30'], stdin=subprocess.DEVNULL,
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     start_new_session=True)
try:
    time.sleep(0.1)
    os.killpg(p.pid, signal.SIGINT)
    assert p.wait(timeout=5) == -signal.SIGINT
    passed += 1
finally:
    try:
        os.killpg(p.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    p.wait()

print(f'{passed} terminal interrupt checks passed')
