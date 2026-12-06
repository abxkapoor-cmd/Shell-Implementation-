#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
S3="${S3:-./build/s3}" python3 tests/test_shell.py
S3="${S3:-./build/s3}" python3 tests/test_interrupts.py
S3="${S3:-./build/s3}" python3 tests/test_extensions.py
S3="${S3:-./build/s3}" python3 tests/test_job_control.py
S3="${S3:-./build/s3}" python3 tests/test_control_and_redirection.py
