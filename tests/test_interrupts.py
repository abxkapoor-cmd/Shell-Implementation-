# test ctrl+c in a terminal
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time

from shell_terminal import Terminal

shell = str(Path(os.environ.get('S3', './build/s3')).resolve())


passed = 0
with tempfile.TemporaryDirectory() as directory:
    terminal = Terminal(directory)
    try:
        # cancel empty and partially typed commands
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

        # keep interrupt output out of redirected files
        target = Path(directory, 'group-output')
        terminal.send(b'(echo READY ; sleep 30 ; echo CANCELED_TAIL) > group-output\n')
        deadline = time.monotonic() + 5
        while not target.exists() or target.read_bytes() != b'READY\n':
            assert time.monotonic() < deadline, 'group did not start'
            terminal.drain(0.02)
        time.sleep(0.1)
        terminal.send(b'\x03')
        terminal.expect(b's3]$ ')
        assert target.read_bytes() == b'READY\n', target.read_bytes()
        terminal.check_alive()
        passed += 1

        # check the child has exited and been reaped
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

# keep normal signal handling outside interactive mode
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
    except (ProcessLookupError, PermissionError):
        pass
    p.wait()

print(f'{passed} terminal interrupt checks passed')
