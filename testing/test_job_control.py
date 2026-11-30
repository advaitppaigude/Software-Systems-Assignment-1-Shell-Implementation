#!/usr/bin/env python3
"""Exercise job control with a controlling terminal and with scripted input."""

import errno
import os
from pathlib import Path
import pty
import re
import select
import signal
import subprocess
import tempfile
import time
import unittest


PROMPT = rb"\x1b\[0;33m\[[^\r\n]* s3\]\$\x1b\[0m "
STARTED = rb"\[(\d+)\] (\d+)\r\n"


class ShellTerminal:
    def __init__(self, binary):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.execv(binary, [binary])
        self.buffer = b""
        self.groups = set()

    def close(self):
        for pgid in self.groups | {self.pid}:
            try:
                os.killpg(pgid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        os.close(self.fd)
        os.waitpid(self.pid, 0)

    def send(self, data):
        os.write(self.fd, data)

    def expect(self, pattern):
        deadline = time.monotonic() + 4
        while True:
            match = re.search(pattern, self.buffer)
            if match:
                self.buffer = self.buffer[match.end():]
                return match
            if not select.select([self.fd], [], [], max(0, deadline - time.monotonic()))[0]:
                raise AssertionError(f"Missing {pattern!r} in terminal output {self.buffer!r}")
            self.buffer += os.read(self.fd, 4096)

    def foreground_group(self, expected):
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            if os.tcgetpgrp(self.fd) == expected:
                return
            time.sleep(0.01)
        raise AssertionError(f"Process group {expected} did not take the terminal")

    def start_background(self, command):
        self.send(command + b"\n")
        job_id, pgid = self.expect(STARTED).groups()
        self.groups.add(int(pgid))
        self.expect(PROMPT)
        self.foreground_group(self.pid)
        return job_id, int(pgid)

    def list_jobs(self):
        self.send(b"jobs\n")
        output = self.expect(rb"(?s)jobs\r\n(.*?)" + PROMPT).group(1)
        return [line.split(maxsplit=2) for line in output.splitlines()]


class JobControlTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(build.cleanup)
        source = Path(__file__).resolve().parent.parent / "src"
        cls.binary = str(Path(build.name) / "s3")
        subprocess.run(
            ["gcc", "-Wall", "-Wextra", "-Werror", "-g",
             *map(str, sorted(source.glob("*.c"))), "-o", cls.binary],
            check=True,
        )

    def terminal(self):
        terminal = ShellTerminal(self.binary)
        self.addCleanup(terminal.close)
        terminal.expect(PROMPT)
        return terminal

    def wait_for_reap(self, pid):
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            try:
                os.kill(pid, 0)
            except OSError as error:
                if error.errno == errno.ESRCH:
                    return
                raise
            time.sleep(0.01)
        self.fail(f"Finished process {pid} was still present")

    def test_stop_resume_and_interrupt_a_pipeline(self):
        terminal = self.terminal()
        job_id, pgid = terminal.start_background(
            b'sh -c "echo pipeline_ready >&2; exec sleep 30" | cat &'
        )
        terminal.expect(rb"pipeline_ready\r\n")
        terminal.send(b"fg %" + job_id + b"\n")
        terminal.foreground_group(pgid)
        terminal.send(b"\x1a")
        terminal.expect(rb"\[" + job_id + rb"\] Stopped\r\n")
        terminal.expect(PROMPT)
        terminal.foreground_group(terminal.pid)

        terminal.send(b"bg\n")
        terminal.expect(rb"\[" + job_id + rb"\] Running\r\n")
        terminal.expect(PROMPT)
        terminal.foreground_group(terminal.pid)

        terminal.send(b"fg\n")
        terminal.foreground_group(pgid)
        terminal.send(b"\x03")
        terminal.expect(PROMPT)
        terminal.foreground_group(terminal.pid)
        self.wait_for_reap(pgid)
        terminal.groups.discard(pgid)

    def test_foreground_subshell_can_read_terminal(self):
        terminal = self.terminal()
        _, pgid = terminal.start_background(b"(cat) &")
        terminal.send(b"fg\n")
        terminal.foreground_group(pgid)
        terminal.send(b"from-terminal\n")
        terminal.expect(rb"from-terminal\r\nfrom-terminal\r\n")
        terminal.send(b"\x04")
        terminal.expect(PROMPT)
        self.wait_for_reap(pgid)
        terminal.groups.discard(pgid)

    def test_finished_job_is_reaped_at_idle_prompt(self):
        terminal = self.terminal()
        _, pid = terminal.start_background(b"true &")
        self.wait_for_reap(pid)
        terminal.groups.discard(pid)
        self.assertEqual(terminal.list_jobs(), [])

    def test_jobs_lists_running_and_stopped_commands(self):
        terminal = self.terminal()
        first_id, first_pgid = terminal.start_background(b"sleep 30 &")
        pipeline = b'sleep "40" | cat > /dev/null'
        second_id, second_pgid = terminal.start_background(pipeline + b" &")

        foreground = b'sh -c "echo job_ready; exec sleep 30"'
        terminal.send(foreground + b"\n")
        terminal.expect(rb"\r\njob_ready\r\n")
        pgid = os.tcgetpgrp(terminal.fd)
        self.assertNotEqual(pgid, terminal.pid)
        terminal.groups.add(pgid)
        terminal.send(b"\x1a")
        stopped_id = terminal.expect(rb"\[(\d+)\] Stopped\r\n").group(1)
        terminal.expect(PROMPT)

        first = b"[" + first_id + b"]"
        second = b"[" + second_id + b"]"
        third = b"[" + stopped_id + b"]"
        active = [
            [first, b"Running", b"sleep 30 &"],
            [second + b"-", b"Running", pipeline + b" &"],
        ]
        self.assertEqual(terminal.list_jobs(), active + [[third + b"+", b"Stopped", foreground]])

        terminal.send(b"bg %" + stopped_id + b"\n")
        terminal.expect(rb"\[" + stopped_id + rb"\] Running\r\n")
        terminal.expect(PROMPT)
        self.assertEqual(terminal.list_jobs(), active + [[third + b"+", b"Running", foreground + b" &"]])

        terminal.send(b"fg %" + stopped_id + b"\n")
        terminal.foreground_group(pgid)
        terminal.send(b"\x03")
        terminal.expect(PROMPT)
        self.wait_for_reap(pgid)
        terminal.groups.discard(pgid)
        self.assertEqual(terminal.list_jobs(), [
            [first + b"-", b"Running", b"sleep 30 &"],
            [second + b"+", b"Running", pipeline + b" &"],
        ])

        for background_pgid in (first_pgid, second_pgid):
            os.killpg(background_pgid, signal.SIGTERM)
            self.wait_for_reap(-background_pgid)
            terminal.groups.discard(background_pgid)
        self.assertEqual(terminal.list_jobs(), [])

    def test_script_background_and_redirected_subshell_pipeline(self):
        with tempfile.TemporaryDirectory() as work:
            Path(work, "input.txt").write_text("abcdef\n")
            result = subprocess.run(
                [self.binary],
                cwd=work,
                input=(
                    'echo "a & b"; (cat) < input.txt | wc -c\n'
                    'cat&echo still_running; sleep 0.05\n'
                    '(sleep 0.25 ; printf done) | cat > result.txt & jobs; echo job_listed; fg\n'
                    'exit\n'
                ),
                text=True,
                capture_output=True,
                timeout=4,
                check=True,
            )
            self.assertEqual(result.stderr, "")
            output = re.sub(r"\[[^]]* s3\]\$ ", "", result.stdout).splitlines()
            self.assertEqual(output[:2], ["a & b", "7"])
            self.assertIn("still_running", output)
            listing = output[output.index("job_listed") - 1]
            self.assertRegex(
                listing, r"^\[\d+\]\+ +Running +\(sleep 0\.25 ; printf done\) \| cat > result\.txt &$"
            )
            self.assertEqual(Path(work, "result.txt").read_text(), "done")


if __name__ == "__main__":
    unittest.main()
