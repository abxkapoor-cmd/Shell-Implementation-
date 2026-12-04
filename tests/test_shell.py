import os
from pathlib import Path
import subprocess
import tempfile

shell = str(Path(os.environ.get('S3',
'./build/s3')).resolve())
passed = 0


def run(text, cwd):
    return subprocess.run(
        [shell],
        input=text,
        text=True,
        capture_output=True,
        cwd=cwd,
        timeout=5,
    )


def compare(text, cwd):
    global passed
    # compare output and files with bash
    with tempfile.TemporaryDirectory(dir=cwd) as case_directory:
        expected = subprocess.run(
            ['bash'],
            input=text,
            text=True,
            capture_output=True,
            cwd=case_directory,
            timeout=5,
        )
        expected_files = {
            p.name: p.read_bytes()
            for p in Path(case_directory).iterdir()
            if p.is_file()
        }
        for path in Path(case_directory).iterdir():
            path.unlink()

        actual = run(text, case_directory)
        actual_files = {
            p.name: p.read_bytes()
            for p in Path(case_directory).iterdir()
            if p.is_file()
        }
        assert actual.stdout == expected.stdout, (text, actual.stdout, expected.stdout)
        assert actual.returncode == 0, (text, actual.stderr)
        assert not actual.stderr, (text, actual.stderr)
        assert actual_files == expected_files, (text, actual_files, expected_files)
    passed += 1


with tempfile.TemporaryDirectory() as directory:
    for text in [
        'echo hello\nexit\n',
        'echo hello | wc -c\n',
        'echo hello|cat\n',
        'echo hello | cat | cat\n',
        'printf "b\\na\\n" | sort | head -n 1 | wc -l\n',
        'seq 1 50000 | cat | wc -l\n',
        'yes | cat | head -n 1\n',
        'echo hello' + ' | cat' * 30 + '\n',
        'echo hello | cat > out\n',
        'echo hello|cat>out\n',
        'echo old > out\necho new | cat > out\n',
        'echo old > out\necho new | cat >> out\n',
        'echo hello | cat >> new-file\n',
        'echo hello > input\ncat < input | cat | wc -l\n',
        'echo hello > input\ncat < input | cat > output\n',
        'echo hello > middle | wc -c\n',
        'echo hello | cat > middle | wc -c\n',
        'echo file > input\necho pipe | cat < input\n',
        'echo hello | cat > "file with spaces"\n',
        'echo hello | echo > out trailing arguments\n',
        'echo ">" | cat > ">"\n',
        'echo "a|b" | cat | wc -c\n',

        'printf "b\\na\\n" | sort\n',
        'echo "|" | cat\n',
        "echo '|'\n",
        'echo \\| | cat\n',
        'seq 1 50000 | wc -l\n',  # exceeds pipe capacity
        'yes | head -n 1\n',  # reader exits before the writer
        'echo hello | cat\necho finished\n',

        'pwd\n',
        'whoami\n',
        'ls\n',
        'echo "hello world"\n',
        "echo 'hello world'\n",
        'echo pre"middle word"post\n',
        'printf "[%s][%s]\\n" "" end\n',
        'echo hello\\ world\n',
        'echo "< > >>"\n',
        'echo \\>\n',
        'echo\thello\tworld\n',
        '\n \t \n echo ok\n',
        'echo final',  # final line without newline
        '',  # normal EOF
        'echo first>out\necho second>>out\ncat<out\n',
        'echo "hello world" > "file with spaces"\ncat < "file with spaces"\n',
        'echo old > out\necho new > out\ncat < out\n',
        'echo > out hello world\ncat < out\n',
        'echo hi > ">"\ncat < ">"\n',
        'echo "a\\qb"\n',
        'exit\necho should-not-run\n',

        'echo a; echo b; echo c\n',
        'echo a;echo b\n',
        'false ; echo runs anyway\n',
        'echo "a;b"\n',
        'echo a ;\n',
        'echo hi | cat ; echo after\n',
        'echo a > out ; echo b >> out ; cat < out\n',

        'echo before ; (echo inside) ; echo after\n',
        '(exit) ; echo parent survived\n',
        'pwd ; (cd / ; pwd) ; pwd\n',

        '(echo hello) > grouped-output\n',
        '(echo hello)>grouped-output\n',
        '(echo hello) > "grouped file with spaces"\n',
        '(echo first) > out ; (echo second) >> out ; cat out\n',
        '(echo old) > out ; (echo new) > out\n',
        'echo hello > input ; (cat) < input\n',
        'echo hello > input ; (cat) < input | wc -c\n',
        '(echo hello) | (cat) > out\n',
        'echo hello | (cat ; echo world) >> out\n',
        'echo hello | (cat) > middle | wc -c\n',
        'echo file > input ; echo pipe | (cat) < input\n',
        '( (echo nested) ) > out\n',
        '((echo nested) > inner ; cat inner) > outer\n',
        '(echo ")" ; echo "(") > out\n',
        '(echo "a;b|c") > out ; cat out\n',
        '(echo hello) > ">"\n',
        'pwd ; (cd / ; pwd) > out ; pwd\n',
        '\t(echo tabbed) > out\n',
        '(echo hello)\t>out\t\n',
        '(echo a ; echo b) | wc -l\n',
        '(echo hello) | wc -c\n',
        'echo hello | (cat)\n',
        '(echo hello) | (cat) | wc -c\n',
        'echo hi | (cat ; (echo nested)) | wc -l\n',
        '(seq 1 50000) | (cat) | wc -l\n',
        'yes | (cat) | head -n 1\n',
        'pwd ; (cd / ; pwd) | cat ; pwd\n',
        '(echo "a;b|c") | cat\n',

        'echo hi | (cat ; echo there)\n',
        '((echo a ; echo b) ; echo c)\n',
        '( ( (echo deep) ) )\n',
        '(cd .. ; pwd) ; pwd\n',

        '(echo hello) > out >> other\n',
        'echo hello | cat > out >> other\n',
        'echo hi > out > other\n',


    ]:
        compare(text, directory)
    for text in [
        'echo hi >\n',
        '(echo hello) >\n',
        'echo hello | (cat) >\n',
        '(echo hello) > > out\n',
        '(echo hello) unexpected\n',
        '(echo hello\n',
        '() > out\n',
        '(echo hello) > missing-directory/out\n',
        '(cat) < missing-file\n',

        '| cat\n',
        'echo hello |\n',
        'echo hello | | cat\n',
        'echo hello | cat |\n',
        'echo hello | cat >\n',
        'echo hello | cat > > out\n',
        'echo hello | cat < missing-file\n',
        'echo hello | cat > missing-directory/out\n',
        'echo hello | cat | echo "unfinished\n',

        'nonexistent-pipeline-program | cat\n',
        'echo "unfinished\n',
        'echo trailing\\\n',
        'echo hi > > out\n',
        'echo ' + 'x ' * 130 + '\n',
        'echo ' + 'x' * 1100 + '\n',
        'cat < missing-file\n',
        'missing-program-for-s3-test\n',
    ]:
        result = run(text + 'echo survived\n', directory)
        assert result.stderr, (text, 'expected error')
        assert result.stdout == 'survived\n', (text, result.stdout)
        passed += 1

# check commands around the length limit
with tempfile.TemporaryDirectory() as directory:
    for size in [1022, 1023]:
        command = 'echo ' + 'x' * (size - len('echo '))
        expected = 'x' * (size - len('echo ')) + '\n'
        for ending in ['',
        '\n']:
            result = run(command + ending, directory)
            assert result.returncode == 0 and not result.stderr, result
            assert result.stdout == expected, result
            passed += 1
        result = subprocess.run(
            [shell, command],
            text=True,
            capture_output=True,
            cwd=directory,
            timeout=5,
        )
        assert result.returncode == 0 and not result.stderr, result
        assert result.stdout == expected, result
        passed += 1

    oversized = [
        'echo ' + 'x' * (1024 - len('echo ')),
        'echo ' + 'x' * 2000,
        'echo "' + 'x' * 2000 + '"',
        '(echo ' + 'x' * 2000 + ')',
        'echo ' + 'x' * 2000 + ' | cat',
        'echo should-not-run > marker ; echo ' + 'x' * 2000,
        'echo ' + 'x' * 8192,
    ]
    for command in oversized:
        for ending in ['',
        '\necho survived\n']:
            result = run(command + ending, directory)
            assert result.returncode == 0, result
            assert result.stdout == ('survived\n' if ending else ''), result
            assert result.stderr == 's3: command line too long\n', result
            assert not list(Path(directory).iterdir()), 'truncated command executed'
            passed += 1
        result = subprocess.run(
            [shell, command],
            text=True,
            capture_output=True,
            cwd=directory,
            timeout=5,
        )
        assert result.returncode == 1 and not result.stdout, result
        assert result.stderr == 's3: command line too long\n', result
        assert not list(Path(directory).iterdir()), 'oversized batch partly executed'
        passed += 1

print(f'{passed} checks passed')
