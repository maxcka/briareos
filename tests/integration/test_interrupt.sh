#!/bin/bash
# A controlling terminal makes Ctrl-C/Ctrl-D exercise actual terminal behavior.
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
import struct
import subprocess
import sys
import tempfile
import termios
import time

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')
fixture = repo / 'tests/data/valid/disassemble_sample.elf'


class Session:
    """Run the CLI as foreground process of its own controlling terminal."""

    def __init__(self, directory):
        self.pending = b''
        self.pid, self.master = pty.fork()
        if self.pid == 0:
            os.chdir(directory)
            environment = dict(os.environ, TERM='dumb', EDITRC='/dev/null', LC_ALL='C',
                               XDG_STATE_HOME=str(Path(directory) / 'state'))
            os.execve(exe, [exe], environment)
        self.reaped = False
        try:
            fcntl.ioctl(self.master, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 120, 0, 0))
            self.prompt()
        except BaseException:
            self.close()
            raise

    def send(self, data):
        """Write terminal bytes completely, including control characters."""
        while data:
            data = data[os.write(self.master, data):]

    def through(self, marker):
        """Consume bytes through a marker with a bounded deadline."""
        deadline = time.monotonic() + 5
        while marker not in self.pending:
            remaining = deadline - time.monotonic()
            assert remaining > 0 and select.select([self.master], [], [], remaining)[0], self.pending
            try:
                chunk = os.read(self.master, 65536)
            except OSError as error:
                raise AssertionError(('terminal read', self.pending)) from error
            assert chunk, self.pending
            self.pending += chunk
        end = self.pending.index(marker) + len(marker)
        result, self.pending = self.pending[:end], self.pending[end:]
        return result.replace(b'\r', b'')

    def prompt(self):
        """Wait for a fresh prompt without accepting command-echo text."""
        return self.through(b'\n> ')

    def command(self, text):
        """Execute one line and wait for the next prompt."""
        self.send(text.encode() + b'\n')
        return self.prompt()

    def finish(self, ending=b'exit\n'):
        """Request normal shutdown, drain output, and require status zero."""
        self.send(ending)
        deadline = time.monotonic() + 5
        while True:
            pid, wait_status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.reaped = True
                # libedit must restore the terminal before normal-flow cleanup.
                required = termios.ICANON | termios.ECHO | termios.ISIG
                assert termios.tcgetattr(self.master)[3] & required == required
                assert os.waitstatus_to_exitcode(wait_status) == 0, wait_status
                break
            assert time.monotonic() < deadline, 'shutdown timed out'
            if select.select([self.master], [], [], 0.05)[0]:
                try:
                    os.read(self.master, 65536)
                except OSError as error:
                    assert error.errno == errno.EIO, error

    def close(self):
        """Reap only this test child on assertion failure as well as success."""
        if not self.reaped:
            os.kill(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)
        os.close(self.master)


with tempfile.TemporaryDirectory() as directory:
    # Cancellation before loading must discard the whole partial command.
    session = Session(directory)
    try:
        session.send(b'load missing-file')
        session.through(b'missing-file')
        session.send(b'\x03')
        assert b'[ERROR]' not in session.prompt()
        assert b'log level: info' in session.command('loglevel')
        assert b'no image is loaded' in session.command('decode main')
        assert b'file loaded:' in session.command(f'load {fixture}')
        session.send(b'load missing-replacement')
        session.through(b'missing-replacement')
        session.send(b'\x03')
        assert b'[ERROR]' not in session.prompt()
        assert b'stp x29, x30' in session.command('decode main')
        # A second signal at an empty prompt must also recover.
        session.send(b'\x03')
        session.prompt()
        assert b'<main>:' in session.command('disassemble main 1')
        # Nonregular ELF sources now fail immediately instead of blocking a
        # replacement load. Script FIFOs below still exercise interrupted open.
        fifo = Path(directory) / 'blocked.elf'
        os.mkfifo(fifo)
        assert b'ELF input must be a regular file' in session.command('load blocked.elf')
        session.send(b'\x03')
        assert b'[ERROR]' not in session.prompt()
        assert b'stp x29, x30' in session.command('decode main')
        session.finish(b'\x04')
    finally:
        session.close()
    # EOF before load and explicit exit after load share normal cleanup.
    for loaded, ending in [(False, b'\x04'), (True, b'exit\n')]:
        session = Session(directory)
        try:
            if loaded:
                session.command(f'load {fixture}')
            session.finish(ending)
        finally:
            session.close()
    # History is bounded in memory: the initial load drops out after 100 queries.
    session = Session(directory)
    try:
        session.command(f'load {fixture}')
        for _ in range(100):
            session.command('loglevel')
        session.send(b'\x1b<\n')
        recalled = session.prompt()
        assert b'log level: info' in recalled and b'file loaded:' not in recalled
        session.finish()
    finally:
        session.close()
    # --script FIFO can be interrupted before a stream is acquired.
    child = subprocess.Popen([exe, '--script', str(fifo)],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        deadline = time.monotonic() + 5
        while 'wait_for_partner' not in Path(f'/proc/{child.pid}/wchan').read_text():
            assert time.monotonic() < deadline, 'script FIFO open did not block'
            select.select([], [], [], 0.01)
        child.send_signal(signal.SIGINT)
        stdout, stderr = child.communicate(timeout=5)
        assert child.returncode == 130 and stdout == stderr == b'', (child.returncode, stdout, stderr)
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
# Flush a successful result before interrupting a batch waiting for more input.
child = subprocess.Popen([exe], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE)
try:
    child.stdin.write(f'load {fixture}\nloglevel\n'.encode())
    child.stdin.flush()
    assert select.select([child.stdout], [], [], 5)[0], 'batch did not flush output'
    assert child.stdout.readline() == b'log level: info\n'
    child.send_signal(signal.SIGINT)
    stdout, stderr = child.communicate(timeout=5)
    assert child.returncode == 130, (child.returncode, stdout, stderr)
    assert b'[ERROR]' not in stderr and b'file loaded:' in stderr
finally:
    if child.poll() is None:
        child.kill()
        child.wait()

# Stop a direct listing while its reader holds the output pipe full.
child = subprocess.Popen([exe, '-d', str(fixture)], stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, pipesize=4096)
try:
    deadline = time.monotonic() + 5
    while 'pipe_write' not in Path(f'/proc/{child.pid}/wchan').read_text():
        assert time.monotonic() < deadline, 'direct disassembly did not block on output'
        select.select([], [], [], 0.01)
    child.send_signal(signal.SIGINT)
    stdout, stderr = child.communicate(timeout=5)
    assert child.returncode == 130, (child.returncode, stderr)
    assert stdout.startswith(b'0x10000 <main>:') and stderr == b''
finally:
    if child.poll() is None:
        child.kill()
        child.wait()
print('CLI interruption/shutdown pseudo-terminal tests: PASSED')
PY
