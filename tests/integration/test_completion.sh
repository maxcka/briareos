#!/bin/bash

# Real libedit keystrokes without pexpect or personal editor configuration.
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
import struct
import subprocess
import sys
import tempfile
import termios
import time

repo = Path(sys.argv[1])


class Session:
    """Run a real interactive CLI on a fixed-size terminal; retain unread bytes."""

    def __init__(self, directory, locale='C'):
        """Start the child in an isolated directory and consume its first prompt."""
        self.master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 120, 0, 0))
        environment = dict(os.environ, TERM='dumb', EDITRC='/dev/null', LC_ALL=locale,
                           XDG_STATE_HOME=str(Path(directory) / 'state'))
        self.child = subprocess.Popen([str(repo / 'briareos')], stdin=slave,
                                      stdout=slave, stderr=slave, cwd=directory,
                                      env=environment, start_new_session=True)
        os.close(slave)
        self.pending = b''
        self.prompt()

    def send(self, data):
        """Write literal terminal keystrokes, including Tab and editing controls."""
        while data:
            data = data[os.write(self.master, data):]

    def prompt(self):
        """Return output through the next prompt, or fail with a bounded timeout."""
        deadline = time.monotonic() + 5
        marker = b'\n> '
        while marker not in self.pending:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.master], [], [], remaining)[0]:
                raise AssertionError(f'timed out waiting for prompt: {self.pending!r}')
            try:
                chunk = os.read(self.master, 65536)
            except OSError as error:
                if error.errno == errno.EIO:
                    raise AssertionError(f'CLI exited before prompt: {self.pending!r}') from error
                raise
            assert chunk, self.pending
            self.pending += chunk
        end = self.pending.index(marker) + len(marker)
        result, self.pending = self.pending[:end], self.pending[end:]
        return result.decode('utf-8', errors='replace')

    def command(self, data):
        """Submit keystrokes as one command and require a fresh prompt."""
        self.send(data + b'\n')
        return self.prompt()

    def close(self):
        """Reap the child and close its terminal, including assertion failures."""
        if self.child.poll() is None:
            self.send(b'\x15exit\n')
            try:
                self.child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.child.kill()
                self.child.wait()
        os.close(self.master)
        assert self.child.returncode == 0, self.child.returncode


with tempfile.TemporaryDirectory() as directory:
    Path(directory, 'zzzz_filename').touch()
    session = Session(directory)
    try:
        assert 'log level: info' in session.command(b'logl\t')
        assert 'log level: info' in session.command(b'   logl\t')
        # Edit inside an already complete token; the old suffix must not survive.
        assert 'log level: info' in session.command(b'loglevel' + b'\x02' * 4 + b'\t')
        # Completing inside a token must still separate a newly typed argument.
        assert 'log level: info' in session.command(b'loglevel' + b'\x02' * 4 + b'\tinfo')
        # Existing arguments after the edited command retain their meaning.
        assert 'log level: error' in session.command(b'logl error' + b'\x01' + b'\x06' * 4 + b'\t')
        assert 'log level: info' in session.command(b'loglevel info')
        session.send(b'd\t\t')
        alternatives = session.prompt()
        assert re.search(r'\bdecode\b', alternatives), alternatives
        assert re.search(r'\bdisassemble\b', alternatives), alternatives
        assert 'log level: info' in session.command(b'\x15loglevel')
        session.send(b'\t\t')
        alternatives = session.prompt()
        for name in ('load', 'print', 'symbols', 'read', 'decode', 'disassemble',
                     'loglevel', 'exit', 'help'):
            assert re.search(r'\b' + name + r'\b', alternatives), (name, alternatives)
        assert not re.search(r'\b(?:function|next)\b', alternatives), alternatives
        missing = session.command(b'\x15zzzz\t')
        assert 'unknown command' in missing and 'zzzz_filename' not in missing, missing
        assert 'log level: info' in session.command(b'loglevel')
        assert 'Usage: decode <vaddr|symbol>' in session.command(b'help dec\t')
        assert 'Usage: decode <vaddr|symbol>' in session.command(b'help "dec\t')
        session.send(b'help \t\t')
        topics = session.prompt()
        assert re.search(r'\busage\b', topics), topics
        assert re.search(r'\bdisassemble\b', topics), topics
        assert 'unknown help topic' in session.command(b'\x15help zzzz\t')
        # Preserve load filename completion using an existing ELF in the cwd.
        Path(directory, 'fixture.elf').symlink_to(repo / 'tests/data/valid/disassemble_sample.elf')
        assert 'file loaded:' in session.command(b'load fixt\t')
        assert 'stp x29, x30' in session.command(b'disassemble main 1')
        assert 'unknown command' in session.command(b'nex\t')
        assert 'unknown command' in session.command(b'func\t')
        assert 'stp x29, x30' in session.command(b'disassemble mai\t1')
        assert 'ELF Header:' in session.command(b'print eh\t')
        assert 'log level: debug' in session.command(b'loglevel deb\t')
        assert 'log level: info' in session.command(b'loglevel inf\t')
        assert 'stp x29, x30' in session.command(b'decode mai\t')
        assert 'stp x29, x30' in session.command(b'disassemble mai\t1')
        assert 'Read ' in session.command(b'read mai\t1')
        assert 'unknown command' in session.command(b'unknown ma\t')
        assert 'file loaded:' in session.command(('load ' + str(repo / 'tests/data/valid/decode_sample.elf')).encode())
        session.send(b'read sample_\t\t')
        alternatives = session.prompt()
        assert 'sample_bss' in alternatives and 'sample_data' in alternatives, alternatives
        assert 'Read ' in session.command(b'\x15read sample_d\t4')
        assert 'file loaded:' in session.command(('load ' + str(repo / 'tests/data/valid/symbols_both.elf')).encode())
        assert 'ret' in session.command(b'decode mai\t')
        rejected = session.command(b'decode pu\t')
        assert "symbol 'pu' not found" in rejected, rejected
        assert 'ret' in session.command(b'decode mai\t')
        failed = session.command(b'load /does/not/exist/completion.elf')
        assert '[ERROR]' in failed, failed
        assert 'ret' in session.command(b'decode mai\t')
        assert 'file loaded:' in session.command(('load ' + str(repo / 'tests/data/valid/disassemble_stripped.elf')).encode())
        rejected = session.command(b'decode mai\t')
        assert "symbol 'mai' not found" in rejected, rejected
        # Wrong argument positions must not substitute symbols for counts.
        rejected = session.command(b'read 0x10000 ma\t')
        assert "invalid size 'ma'" in rejected, rejected
        assert 'Read ' in session.command(b'read 0x10000 1')
        Path(directory, 'nested').mkdir()
        Path(directory, 'nested', 'program.elf').symlink_to(repo / 'tests/data/valid/disassemble_sample.elf')
        assert 'file loaded:' in session.command(b'load nest\tprog\t')
        Path(directory, 'space file.elf').symlink_to(repo / 'tests/data/valid/disassemble_sample.elf')
        for prefix in (b'load spac\t', b'load "spac\t', b"load 'spac\t", b'load space\\ f\t'):
            completed = session.command(prefix)
            assert 'file loaded:' in completed and '[ERROR]' not in completed, completed
            assert 'stp x29, x30' in session.command(b'decode main')
        for name, prefix in [("single'file.elf", b"load 'sing\t"),
                             ('double"file.elf', b'load "doub\t'),
                             ('back\\slash.elf', b'load back\t')]:
            Path(directory, name).symlink_to(repo / 'tests/data/valid/disassemble_sample.elf')
            completed = session.command(prefix)
            assert 'file loaded:' in completed and '[ERROR]' not in completed, completed
        Path(directory, 'space dir').mkdir()
        Path(directory, 'space dir', 'inside file.elf').symlink_to(repo / 'tests/data/valid/disassemble_sample.elf')
        completed = session.command(b'load "space d\tins\t')
        assert 'file loaded:' in completed and '[ERROR]' not in completed, completed
        assert 'log level: info' in session.command(b'loglevel' + b' ' * (4096 - 8))
        rejected = session.command(b'exit' + b' ' * 4093)
        assert 'exceeds 4096 bytes' in rejected, rejected[-500:]
        assert 'stp x29, x30' in session.command(b'decode main')
    finally:
        session.close()

    Path(directory, 'café file.elf').symlink_to(repo / 'tests/data/valid/disassemble_sample.elf')
    session = Session(directory, locale='C.UTF-8')
    try:
        for prefix in ('load café\\ f\t', 'load "café f\t'):
            completed = session.command(prefix.encode())
            assert 'file loaded:' in completed and '[ERROR]' not in completed, completed
            assert 'stp x29, x30' in session.command(b'decode main')
    finally:
        session.close()

# Piped Tabs remain input whitespace, never an interactive completion request.
result = subprocess.run([str(repo / 'briareos')], input='logl\t\nloglevel\nexit\n',
                        text=True, capture_output=True, check=False)
assert result.returncode == 1, result.stderr
assert 'unknown command' in result.stderr, result.stderr
assert 'log level: info' in result.stdout
print('CLI command/argument completion pseudo-terminal tests: PASSED')
PY
