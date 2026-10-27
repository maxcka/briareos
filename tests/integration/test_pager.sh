#!/bin/bash
# Exercise the real viewer with a controlling terminal and deterministic sizing.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
import errno
import fcntl
import os
from pathlib import Path
import pty
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')
fixture = repo / 'tests/data/valid/disassemble_sample.elf'
pager_prompt = b'q quit'
ansi = re.compile(rb'\x1b\[[0-?]*[ -/]*[@-~]')


class Session:
    """Give the CLI a foreground controlling terminal, just as a real shell does."""

    def __init__(self, directory, rows=24, columns=120, **environment):
        self.pending = b''
        self.reaped = False
        self.pid, self.master = pty.fork()
        if self.pid == 0:
            os.chdir(directory)
            env = dict(os.environ, TERM='xterm', EDITRC='/dev/null', LC_ALL='C',
                       LESSKEYIN='/dev/null', LESSKEY='/dev/null',
                       XDG_STATE_HOME=str(Path(directory) / 'state'))
            env.update(environment)
            os.execve(exe, [exe], env)
        try:
            fcntl.ioctl(self.master, termios.TIOCSWINSZ,
                        struct.pack('HHHH', rows, columns, 0, 0))
            self.prompt()
            assert b'file loaded:' in self.command(f'load {fixture}')
        except BaseException:
            self.close()
            raise

    def send(self, data):
        """Write all supplied keyboard bytes to the terminal."""
        while data:
            data = data[os.write(self.master, data):]

    def through(self, marker):
        """Wait for and consume a marker, failing rather than hanging on regressions."""
        deadline = time.monotonic() + 5
        while marker not in self.pending:
            remaining = deadline - time.monotonic()
            assert remaining > 0 and select.select([self.master], [], [], remaining)[0], self.pending
            chunk = os.read(self.master, 65536)
            assert chunk, self.pending
            self.pending = ansi.sub(b'', self.pending + chunk).replace(b'\r', b'')
        end = self.pending.index(marker) + len(marker)
        result, self.pending = self.pending[:end], self.pending[end:]
        return ansi.sub(b'', result).replace(b'\r', b'')

    def prompt(self):
        """Wait for the CLI prompt, distinct from the viewer status line."""
        return self.through(b'\n> ')

    def command(self, text):
        """Execute an ordinary command that should return without a viewer."""
        self.send(text.encode() + b'\n')
        return self.prompt()

    def view(self, command):
        """Enter the viewer and require it to stop before printing the last row."""
        self.send(command.encode() + b'\n')
        screen = self.through(pager_prompt)
        assert b'<long_run>:' in screen, screen
        assert b'<long_run+0x400>:' not in screen, screen
        assert b'\n> ' not in screen, screen
        return screen

    def finish(self):
        """Require clean exit and restoration of canonical terminal input/echo."""
        self.send(b'exit\n')
        deadline = time.monotonic() + 5
        while True:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.reaped = True
                assert os.waitstatus_to_exitcode(status) == 0, status
                required = termios.ICANON | termios.ECHO | termios.ISIG
                assert termios.tcgetattr(self.master)[3] & required == required
                return
            assert time.monotonic() < deadline, 'shutdown timed out'
            if select.select([self.master], [], [], 0.05)[0]:
                try:
                    os.read(self.master, 65536)
                except OSError as error:
                    assert error.errno == errno.EIO

    def close(self):
        """Always reap the CLI child, including when a test assertion fails."""
        if not self.reaped:
            # Kill the whole test process group, including a blocked viewer.
            os.killpg(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)
        os.close(self.master)


assert shutil.which('less'), 'pager integration tests require less'
with tempfile.TemporaryDirectory() as directory:
    session = Session(directory)
    try:
        # The compact list stays direct; long help shares the real viewer.
        compact = session.command('help')
        assert b'Commands:' in compact and pager_prompt not in compact
        assert b'Tab completes' not in compact
        assert b'unknown help topic' in session.command('help invalid')
        for command, first_line in [('help u\t', b'General usage'),
                                    ('help disassemble', b'disassemble -')]:
            session.send(command.encode() + b'\n')
            screen = session.through(pager_prompt)
            assert first_line in screen and b'Help -' in screen, screen
            session.send(b' ')
            session.through(pager_prompt)
            session.send(b'q')
            assert b'[ERROR]' not in session.prompt()
        session.send(b'help usage\n')
        session.through(pager_prompt)
        session.send(b'\x03')
        assert b'[ERROR]' not in session.prompt()
        assert b'stp x29, x30' in session.command('decode main')
        short = session.command('disassemble main')
        assert b'<main>:' in short and b'<main+0x3c>:' in short
        assert pager_prompt not in short
        session.view('disassemble long_run')
        session.send(b' ')
        forward = session.through(pager_prompt)
        assert b'<long_run+0x' in forward
        session.send(b'b')
        assert b'<long_run>:' in session.through(pager_prompt)
        session.send(b'\n')
        assert b'<long_run+0x' in session.through(pager_prompt)
        session.send(b'/long_run[+]0x3f0\n')
        assert b'<long_run+0x3f0>:' in session.through(pager_prompt)
        session.send(b'G')
        assert b'<long_run+0x400>:' in session.through(pager_prompt)
        session.send(b'q')
        assert b'[ERROR]' not in session.prompt()
        assert b'unknown command' in session.command('next')
        assert b'stp x29, x30' in session.command('decode main')
        # Explicit counts and address expressions use the same pager.
        session.view('disassemble long_run 100')
        session.send(b'q')
        session.prompt()
        session.send(b'disassemble long_run+0x190 100\n')
        assert b'<long_run+0x190>:' in session.through(pager_prompt)
        session.send(b'q')
        session.prompt()
        # A terminal interrupt cancels the viewer and preserves the loaded ELF.
        session.view('disassemble long_run')
        session.send(b'\x03')
        assert b'[ERROR]' not in session.prompt()
        assert b'stp x29, x30' in session.command('decode main')
        # Signals sent to the CLI alone must be forwarded to the viewer.
        session.view('disassemble long_run')
        os.kill(session.pid, signal.SIGINT)
        assert b'[ERROR]' not in session.prompt()
        assert b'stp x29, x30' in session.command('decode main')
        session.finish()
    finally:
        session.close()

    # Reserve a prompt row at the screen-height boundary; count wrapping too.
    session = Session(directory, rows=17)
    try:
        assert pager_prompt not in session.command('disassemble main')
        session.finish()
    finally:
        session.close()
    for rows, columns in [(16, 120), (24, 40)]:
        session = Session(directory, rows=rows, columns=columns)
        try:
            session.send(b'disassemble main\n')
            assert b'<main>:' in session.through(pager_prompt)
            session.send(b'q')
            session.prompt()
            session.finish()
        finally:
            session.close()

    # No installed viewer: print the entire capture and keep the CLI usable.
    session = Session(directory, PATH=directory)
    try:
        output = session.command('disassemble long_run')
        assert len(re.findall(rb'^0x[0-9a-f]+', output, re.M)) == 257
        assert b'<long_run+0x400>:' in output
        help_output = session.command('help usage')
        assert b'General usage' in help_output and b'Batch mode and diagnostics' in help_output
        assert pager_prompt not in help_output
        assert b'stp x29, x30' in session.command('decode main')
        session.finish()
    finally:
        session.close()

    # A pager that starts but fails must report the error and restore the prompt.
    fake = Path(directory) / 'less'
    fake.write_text('#!/bin/sh\nexit 3\n')
    fake.chmod(0o755)
    session = Session(directory, PATH=directory)
    try:
        assert b'output pager failed' in session.command('disassemble long_run')
        assert b'stp x29, x30' in session.command('decode main')
        session.finish()
    finally:
        session.close()

    # Full batch output must not consult even an installed, failing pager.
    commands = f'load {fixture}\ndisassemble long_run\nhelp usage\nexit\n'
    result = subprocess.run([exe], input=commands, text=True, capture_output=True,
                            env=dict(os.environ, PATH=directory), timeout=5)
    assert result.returncode == 0, result.stderr
    assert len(re.findall(r'^0x[0-9a-f]+', result.stdout, re.M)) == 257
    assert 'Disassembly -' not in result.stdout
    assert 'Batch mode and diagnostics' in result.stdout and 'Help -' not in result.stdout

    # libedit input with redirected stdout must also produce the full scan.
    master, slave = pty.openpty()
    try:
        process = subprocess.Popen([exe], stdin=slave, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True,
                                   env=dict(os.environ, PATH=directory, TERM='dumb',
                                            XDG_STATE_HOME=str(Path(directory) / 'state')))
        os.write(master, commands.encode())
        output, diagnostic = process.communicate(timeout=5)
        assert process.returncode == 0, diagnostic
        assert len(re.findall(r'^0x[0-9a-f]+', output, re.M)) == 257
        assert 'Disassembly -' not in output
        assert 'Batch mode and diagnostics' in output and 'Help -' not in output
    finally:
        if 'process' in locals() and process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
        os.close(slave)

print('CLI pager integration tests passed')
PY
