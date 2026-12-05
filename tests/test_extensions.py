import os
from pathlib import Path
import subprocess
import tempfile

SHELL = str(Path(os.environ.get("S3", "./build/s3")).resolve())
passed = 0


def fixture(directory):
    root = Path(directory)
    (root / "sub").mkdir()
    (root / "a.txt").write_text("z\na\n")
    (root / "b.txt").write_text("b\n")
    (root / "space name.txt").write_text("space\n")
    (root / ".hidden.txt").write_text("hidden\n")
    (root / "literal*.dat").write_text("literal\n")
    (root / "sub" / "child.txt").write_text("child\n")


def files(directory):
    root = Path(directory)
    return {
        str(path.relative_to(root)): path.read_bytes().replace(str(root).encode(), b"<cwd>").replace(b"/private<cwd>", b"<cwd>")
        for path in root.rglob("*") if path.is_file()
    }


def compare(command):
    global passed
    with tempfile.TemporaryDirectory() as expected_dir, tempfile.TemporaryDirectory() as actual_dir:
        fixture(expected_dir)
        fixture(actual_dir)
        expected = subprocess.run(["bash", "-c", command], cwd=expected_dir,
                                  text=True, capture_output=True, timeout=5)
        actual = subprocess.run([SHELL, "-c", command], cwd=actual_dir,
                                text=True, capture_output=True, timeout=5)
        expected_out = expected.stdout.replace(expected_dir, "<cwd>")
        actual_out = actual.stdout.replace(actual_dir, "<cwd>")
        # macOS resolves temporary paths through their private alias
        expected_out = expected_out.replace("/private<cwd>", "<cwd>")
        actual_out = actual_out.replace("/private<cwd>", "<cwd>")
        assert actual_out == expected_out, (command, actual_out, expected_out, actual.stderr)
        assert actual.returncode == expected.returncode, (
            command, actual.returncode, expected.returncode, actual.stderr)
        assert files(actual_dir) == files(expected_dir), command
        assert not actual.stderr, (command, actual.stderr)
    passed += 1


for command in [
    "sort < a.txt > sorted",
    "sort > sorted < a.txt",
    "cat < a.txt > out ; cat < b.txt >> out ; cat out",
    "echo hi > first > second ; cat first second",
    "echo old > out ; echo new >> out > other ; cat out other",
    "> leading echo hello ; cat leading",
    "cat < a.txt < b.txt > out ; cat out",
    "sort < a.txt | cat > first >> second ; cat first second",
    "(sort) < a.txt > out ; cat out",
    "(echo one ; (echo two)) > first >> second ; cat first second",
    "echo hi | (cat) > first > second ; cat first second",
    "echo hi > first | cat > second ; cat first second",
    "cd sub > cd-log ; pwd",
    "pwd ; cd sub > cd-log ; cd - > previous ; cat sub/previous ; pwd",
    "cd > cd-log ; pwd",
    "(cd sub > cd-log ; pwd) ; pwd",
    "cd sub | cat ; pwd",
    "exit > exit-log ; echo should-not-run",
    "(exit 7) > exit-log",
    "exit 7 | cat",
    "echo hi | exit 3",
    "false",
    "true",
    "false ; true",
    "true ; false",
    "exit 7",
    "exit -1",
    "exit 256",
    "(false)",
    "((false))",
    "true | false",
    "false | true",
    "printf '<%s>\\n' *.txt",
    "printf '<%s>\\n' ?.txt",
    "printf '<%s>\\n' [ab].txt",
    "printf '<%s>\\n' sub/*.txt",
    "printf '<%s>\\n' '*.txt'",
    'printf \'<%s>\\n\' "*.txt"',
    "printf '<%s>\\n' \\*.txt",
    "printf '<%s>\\n' \"a\"*.txt",
    "printf '<%s>\\n' *\".txt\"",
    "printf '<%s>\\n' no-such-*.xyz",
    "printf '<%s>\\n' .h*",
    "printf '<%s>\\n' literal\\*.dat",
    "printf '<%s>\\n' literal\\**",
    "printf '<%s>\\n' *.txt | sort | wc -l",
    "(printf '<%s>\\n' *.txt) > expanded ; cat expanded",
    "echo match > b.t?t ; cat b.txt",
    "printf '[%s]\\n' '' 'a b' pre\"two words\"post",
    "sleep 0.02 & wait",
    "sleep 0.02 | cat & wait",
    "sleep 0.02 & sleep 0.01 & wait",
    "(echo background > bg-result) & wait ; cat bg-result",
    "sh -c 'exit 7' & wait %1",
    "sh -c 'exit 7' & sleep 0.1 ; wait",
    "false ; exit",
    "false ; (exit)",
    "printf '<%s>\\n' '['*",
    "printf '<%s>\\n' a'?'*",
]:
    # use a real home directory for the no argument cd test
    if command == "cd > cd-log ; pwd":
        continue
    compare(command)

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "home").mkdir()
    env = dict(os.environ, HOME=str(root / "home"))
    result = subprocess.run([SHELL, "-c", "cd > cd-log ; pwd"], cwd=root,
                            env=env, text=True, capture_output=True, timeout=5)
    assert result.returncode == 0 and not result.stderr, result
    assert result.stdout.strip() == str((root / "home").resolve()), result
    assert (root / "cd-log").read_bytes() == b""
    passed += 1

for command, status in [
    ("missing-program-for-s3-extension-test", 127),
    ("exit not-a-number", 2),
    ("exit 1 2", 1),
    ("cat < missing-file", 1),
    ("echo hi > missing-directory/out", 1),
    ("echo hi |", 2),
    ("echo hi && echo there", 2),
    ("echo hi || echo there", 2),
    ("echo hi & & echo there", 2),
    ("(echo hi", 2),
    ("echo hi)", 2),
    ("fg", 1),
    ("bg", 1),
    ("wait %999", 127),
]:
    with tempfile.TemporaryDirectory() as directory:
        result = subprocess.run([SHELL, "-c", command], cwd=directory,
                                text=True, capture_output=True, timeout=5)
        assert result.returncode == status and result.stderr, (command, result)
        passed += 1

# retain a completed job status until wait consumes it
result = subprocess.run([SHELL, "-c", "sh -c 'exit 7' & sleep 0.1 ; wait %1"],
                        text=True, capture_output=True, timeout=5)
assert result.returncode == 7 and not result.stderr, result
passed += 1

with tempfile.TemporaryDirectory() as directory:
    fixture(directory)
    result = subprocess.run([SHELL, "-c", "echo hi > *.txt"], cwd=directory,
                            text=True, capture_output=True, timeout=5)
    assert result.returncode == 1 and "ambiguous redirection" in result.stderr, result
    assert Path(directory, "a.txt").read_text() == "z\na\n"
    passed += 1

# failed redirection must not execute the builtin or change the directory
with tempfile.TemporaryDirectory() as directory:
    Path(directory, "sub").mkdir()
    result = subprocess.run([SHELL, "-c", "cd sub > missing/out ; pwd"], cwd=directory,
                            text=True, capture_output=True, timeout=5)
    assert result.returncode == 0 and result.stderr, result
    assert result.stdout.strip() == str(Path(directory).resolve()), result
    passed += 1

print(f"{passed} extension checks passed")
