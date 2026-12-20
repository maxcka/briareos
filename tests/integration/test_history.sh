#!/bin/bash
# Exercise persistent libedit recall with isolated per-user state directories.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
import errno
import fcntl
import os
from pathlib import Path
import pty
import select
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import termios
import time

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')


class Session:
    """Start an interactive CLI with a controlling terminal and explicit state."""

    def __init__(self, directory, state, **overrides):
        self.pending = b''
        self.reaped = False
        self.pid, self.master = pty.fork()
        if self.pid == 0:
            os.chdir(directory)
            environment = dict(os.environ, TERM='dumb', EDITRC='/dev/null', LC_ALL='C',
                               XDG_STATE_HOME=str(state))
            for key, value in overrides.items():
                if value is None:
                    environment.pop(key, None)
                else:
                    environment[key] = str(value)
            os.execve(exe, [exe], environment)
        try:
            fcntl.ioctl(self.master, termios.TIOCSWINSZ,
                        struct.pack('HHHH', 24, 120, 0, 0))
            self.startup = self.prompt()
        except BaseException:
            self.close()
            raise

    def send(self, data):
        """Deliver all terminal bytes, including libedit keys and control codes."""
        while data:
            data = data[os.write(self.master, data):]

    def through(self, marker):
        """Consume through a marker, with a bounded deadline on every assertion."""
        deadline = time.monotonic() + 5
        while marker not in self.pending:
            remaining = deadline - time.monotonic()
            assert remaining > 0 and select.select([self.master], [], [], remaining)[0], self.pending
            chunk = os.read(self.master, 65536)
            assert chunk, self.pending
            self.pending += chunk
        end = self.pending.index(marker) + len(marker)
        result, self.pending = self.pending[:end], self.pending[end:]
        return result.replace(b'\r', b'')

    def prompt(self):
        """Wait for a fresh CLI prompt, distinct from command echo."""
        return self.through(b'\n> ')

    def command(self, text):
        """Execute one command and collect its result and terminal diagnostics."""
        self.send(text.encode() + b'\n')
        return self.prompt()

    def finish(self, ending=b'\x04'):
        """Exit via EOF or exit, requiring status zero and restored terminal flags."""
        self.send(ending)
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
        """Reap this test child, including failure paths and simulated crashes."""
        if not self.reaped:
            os.kill(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)
        os.close(self.master)


def entries(state):
    """Read the public plain-text history format, preserving command whitespace."""
    return (state / 'briareos/history').read_text().splitlines()


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    state = root / 'state'
    session = Session(directory, state)
    try:
        assert b'[ERROR]' not in session.startup
        session.command('help decode')
        session.command('loglevel debug')
        assert entries(state) == ['help decode', 'loglevel debug']
        history = state / 'briareos/history'
        assert stat.S_IMODE(history.stat().st_mode) == 0o600
        assert stat.S_IMODE(history.parent.stat().st_mode) == 0o700
        assert stat.S_IMODE(history.with_name('history.lock').stat().st_mode) == 0o600
        # Blank input, a cancelled edit, and an overlong line must not persist.
        session.command('   ')
        session.send(b'loglevel error')
        session.through(b'error')
        session.send(b'\x03')
        session.prompt()
        assert b'exceeds 4096 bytes' in session.command('x' * 4097)
        assert entries(state) == ['help decode', 'loglevel debug']
        session.finish()
    finally:
        session.close()
    # A restart supports both ordinary Up recall and libedit reverse search.
    session = Session(directory, state)
    try:
        session.send(b'\x1b[A\n')
        assert b'log level: debug' in session.prompt()
        session.send(b'\x12help decode\x05\n')
        assert b'Usage: decode <vaddr|symbol>' in session.prompt()
        # Right Arrow accepts the match in both normal and application mode.
        # The line remains editable until Enter, with no arrow bytes inserted.
        for right in (b'\x1b[C', b'\x1bOC'):
            # Ctrl-E moves to the end so the trailing space tests editability.
            session.send(b'\x12help dec' + right + b'\x05 \n')
            assert b'Usage: decode <vaddr|symbol>' in session.prompt()
            assert entries(state)[-1] == 'help decode '
        # Outside search, Right Arrow still moves one character in the line.
        session.send(b'hlp decode\x01\x1b[Ce\n')
        assert b'Usage: decode <vaddr|symbol>' in session.prompt()
        assert b'unknown help topic' in session.command('help missing')
        assert entries(state)[-1] == 'help missing'  # Accepted failures are history too.
        session.finish(b'exit\n')
        assert entries(state)[-1] == 'exit'
    finally:
        session.close()
    # Saving on entry keeps completed commands even without normal cleanup.
    session = Session(directory, state)
    try:
        session.command('loglevel error')
    finally:
        session.close()  # SIGKILL, with no graceful shutdown/save hook.
    assert entries(state)[-1] == 'loglevel error'

    # Both the session list and disk keep the latest 100 commands.
    state = root / 'bounded'
    session = Session(directory, state)
    try:
        commands = ['loglevel info' + ' ' * i for i in range(105)]
        for command in commands:
            session.command(command)
        assert entries(state) == commands[-100:]
        session.send(b'\x1b<\n')  # Oldest retained libedit entry.
        session.prompt()
        assert entries(state)[-1] == commands[5]
        session.finish()
    finally:
        session.close()

    # Concurrent processes merge new commands instead of rewriting stale lists.
    state = root / 'concurrent'
    first = Session(directory, state)
    second = Session(directory, state)
    try:
        first.command('help read')
        second.command('help decode')
        commands_a = [f'from_a_{i:02d}' for i in range(20)]
        commands_b = [f'from_b_{i:02d}' for i in range(20)]
        first.send(('\n'.join(commands_a) + '\n').encode())
        second.send(('\n'.join(commands_b) + '\n').encode())
        for _ in commands_a:
            first.prompt()
        for _ in commands_b:
            second.prompt()
        saved = entries(state)
        assert len(saved) == 42 and saved[:2] == ['help read', 'help decode'], saved
        assert [line for line in saved if line.startswith('from_a_')] == commands_a
        assert [line for line in saved if line.startswith('from_b_')] == commands_b
        second.finish()
        first.finish()
        assert entries(state) == saved  # Closing cannot overwrite a peer's entries.
    finally:
        first.close()
        second.close()

    # The fallback path uses HOME only in these isolated child environments.
    for xdg in (None, '', 'relative-state'):
        fallback_home = root / f'fallback-{xdg}'
        session = Session(directory, root / 'unused', XDG_STATE_HOME=xdg, HOME=fallback_home)
        try:
            session.command('loglevel')
            session.finish()
            assert entries(fallback_home / '.local/state') == ['loglevel']
        finally:
            session.close()
    assert not (root / 'relative-state').exists()

    # Corrupt/overlong stored lines are skipped, and imports remain bounded.
    state = root / 'imported'
    history = state / 'briareos/history'
    history.parent.mkdir(parents=True)
    good = ['loglevel info' + ' ' * i for i in range(130)]
    history.write_bytes(('\n'.join(good) + '\n' + 'x' * 5000 + '\n').encode() +
                        b'loglevel debug\x00payload\n   \n')
    session = Session(directory, state)
    try:
        assert b'[ERROR]' not in session.startup
        session.send(b'\x1b<\n')
        assert b'log level: info' in session.prompt()
        assert entries(state) == good[-99:] + [good[30]]
        session.finish()
    finally:
        session.close()

    # Invalid storage is nonfatal and reported once; memory recall still works.
    blocked = root / 'not-a-directory'
    blocked.write_text('unchanged')
    session = Session(directory, blocked)
    try:
        assert session.startup.count(b'[ERROR]') == 1 and b'command history' in session.startup
        assert b'[ERROR]' not in session.command('loglevel error')
        session.send(b'\x1b[A\n')
        assert b'log level: error' in session.prompt()
        session.finish()
        assert blocked.read_text() == 'unchanged'
    finally:
        session.close()
    # Missing location information also falls back to working in-memory recall.
    session = Session(directory, root / 'unused', XDG_STATE_HOME=None, HOME=None)
    try:
        assert b'command history needs' in session.startup
        assert b'log level: info' in session.command('loglevel')
        session.finish()
    finally:
        session.close()
    # A later storage failure disables retries, leaving the previous file intact.
    state = root / 'failed-save'
    session = Session(directory, state)
    try:
        session.command('loglevel')
        history = state / 'briareos/history'
        backup = history.with_name('backup')
        history.rename(backup)
        history.mkdir()
        assert b'command history' in session.command('loglevel error')
        assert b'[ERROR]' not in session.command('loglevel info')
        assert backup.read_text() == 'loglevel\n'
        session.finish()
    finally:
        session.close()

    # A blocked save can be interrupted without hanging or executing its command.
    state = root / 'locked'
    session = Session(directory, state)
    try:
        lock_fd = os.open(state / 'briareos/history.lock', os.O_RDWR)
        try:
            fcntl.flock(lock_fd, fcntl.LOCK_EX)
            session.send(b'loglevel error\n')
            deadline = time.monotonic() + 5
            while 'lock' not in Path(f'/proc/{session.pid}/wchan').read_text():
                assert time.monotonic() < deadline, 'CLI did not wait for the history lock'
                select.select([], [], [], 0.01)
            session.send(b'\x03')
            assert b'[ERROR]' not in session.prompt()
        finally:
            os.close(lock_fd)
        assert b'log level: info' in session.command('loglevel')
        session.finish()
    finally:
        session.close()

    # A history symlink or FIFO is rejected promptly without touching its target.
    for kind in ('symlink', 'fifo'):
        state = root / kind
        history = state / 'briareos/history'
        history.parent.mkdir(parents=True)
        sentinel = root / 'sentinel'
        sentinel.write_text('unchanged')
        if kind == 'symlink':
            history.symlink_to(sentinel)
        else:
            os.mkfifo(history)
        session = Session(directory, state)
        try:
            assert session.startup.count(b'[ERROR]') == 1
            assert b'[ERROR]' not in session.command('loglevel')
            session.finish()
            assert sentinel.read_text() == 'unchanged'
        finally:
            session.close()

    # Noninteractive startup paths neither read nor create history state.
    state = root / 'batch'
    script = root / 'commands.txt'
    script.write_text('loglevel\n')
    for options in [[], ['--batch'], ['--script', '-'], ['--script', str(script)],
                    ['--help'], ['--version']]:
        result = subprocess.run([exe, *options], input='loglevel\n', text=True,
                                capture_output=True, env=dict(os.environ, XDG_STATE_HOME=str(state)),
                                timeout=5)
        assert result.returncode == 0 and result.stderr == '', result
        assert not state.exists()

print('CLI persistent history integration: PASSED')
PY
