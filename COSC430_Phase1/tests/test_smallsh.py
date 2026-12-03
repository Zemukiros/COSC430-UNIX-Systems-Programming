#!/usr/bin/env python3
"""Phase 1 shell smoke/integration tests. Uses a real pseudo-terminal.
Install optional dependency with: sudo apt install python3-pexpect
Run with: make test
"""
import os
import re
import subprocess
import time
import unittest
from pathlib import Path

try:
    import pexpect
except ImportError as exc:
    raise SystemExit('Install python3-pexpect: sudo apt install python3-pexpect') from exc

SHELL = str(Path(__file__).resolve().parents[1] / 'smallsh')
PROMPT = r'smallsh\$ '


class SmallshTests(unittest.TestCase):
    def setUp(self):
        self.child = pexpect.spawn(SHELL, encoding='utf-8', timeout=6, echo=False)
        self.child.expect(PROMPT)

    def tearDown(self):
        if self.child.isalive():
            self.child.sendline('exit')
            try:
                self.child.expect(pexpect.EOF, timeout=3)
            except (pexpect.TIMEOUT, pexpect.EOF):
                self.child.close(force=True)
        else:
            self.child.close()

    def command(self, command):
        self.child.sendline(command)
        self.child.expect(PROMPT)
        return self.child.before

    def test_foreground_exec_and_quoting(self):
        out = self.command('echo "hello from shell"; printf "done\\n"')
        self.assertIn('hello from shell', out)
        self.assertIn('done', out)

    def test_shell_survives_invalid_command(self):
        out = self.command('this-command-does-not-exist')
        self.assertIn('No such file or directory', out)
        self.assertIn('still running', self.command('echo "still running"'))

    def test_background_jobs_and_kill(self):
        out = self.command('sleep 30 &')
        self.assertRegex(out, r'\[1\] \d+')
        self.assertIn('Running', self.command('jobs'))
        self.command('kill %1')
        time.sleep(0.15)
        self.assertNotIn('Running', self.command('jobs'))

    def test_ctrl_c_foreground_only(self):
        self.child.sendline('sleep 30')
        time.sleep(0.30)  # Ensure terminal ownership transferred to the child.
        self.child.sendcontrol('c')
        self.child.expect('Terminated by signal 2')
        self.child.expect(PROMPT)
        self.assertIn('shell survived', self.command('echo "shell survived"'))

    def test_ctrl_c_does_not_kill_background_job(self):
        self.command('sleep 30 &')
        self.child.sendline('sleep 30')
        time.sleep(0.30)
        self.child.sendcontrol('c')
        self.child.expect('Terminated by signal 2')
        self.child.expect(PROMPT)
        self.assertIn('Running', self.command('jobs'))
        self.command('kill %1')

    def test_ctrl_c_at_prompt(self):
        self.child.sendcontrol('c')
        self.child.expect(PROMPT)
        self.assertIn('alive', self.command('echo alive'))

    def test_ctrl_z_jobs_bg_fg(self):
        self.child.sendline('sleep 30')
        time.sleep(0.30)
        self.child.sendcontrol('z')
        self.child.expect(r'\[1\] Stopped')
        self.child.expect(PROMPT)
        self.assertIn('Stopped', self.command('jobs'))
        self.assertIn('Running', self.command('bg %1'))
        self.assertIn('Running', self.command('jobs'))
        self.child.sendline('fg %1')
        time.sleep(0.30)
        self.child.sendcontrol('c')
        self.child.expect('Terminated by signal 2')
        self.child.expect(PROMPT)
        self.assertNotIn('Running', self.command('jobs'))

    def test_background_exits_and_is_reaped(self):
        out = self.command('sleep 1 &')
        self.assertRegex(out, r'\[1\] \d+')
        time.sleep(1.20)
        out = self.command('jobs')
        self.assertNotIn('Running', out)

    def test_kill_with_named_signal(self):
        self.command('sleep 30 &')
        self.command('kill -STOP %1')
        time.sleep(0.15)
        self.assertIn('Stopped', self.command('jobs'))
        self.command('kill -KILL %1')
        time.sleep(0.15)
        self.assertNotIn('Stopped', self.command('jobs'))


class BatchTests(unittest.TestCase):
    def test_noninteractive_mode_and_cd(self):
        result = subprocess.run(
            [SHELL], input='cd /tmp\npwd\necho "quoted text"; echo second\n',
            text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=5
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('/tmp', result.stdout)
        self.assertIn('quoted text', result.stdout)
        self.assertIn('second', result.stdout)


if __name__ == '__main__':
    unittest.main(verbosity=2)
