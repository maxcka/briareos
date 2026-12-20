#!/bin/bash
# Inspect real terminal frames, timing, queued input, and cancellation recovery.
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
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')
hide = b'\x1b[?25l'
show = b'\x1b[?25h'
up = b'\x1b[6A'
ansi = re.compile(rb'\x1b\[[0-?]*[ -/]*[@-~]')
logo = [
    '██████╗ ██████╗ ██╗ █████╗ ██████╗ ███████╗ ██████╗ ███████╗',
    '██╔══██╗██╔══██╗██║██╔══██╗██╔══██╗██╔════╝██╔═══██╗██╔════╝',
    '██████╔╝██████╔╝██║███████║██████╔╝█████╗  ██║   ██║███████╗',
    '██╔══██╗██╔══██╗██║██╔══██║██╔══██╗██╔══╝  ██║   ██║╚════██║',
    '██████╔╝██║  ██║██║██║  ██║██║  ██║███████╗╚██████╔╝███████║',
    '╚═════╝ ╚═╝  ╚═╝╚═╝╚═╝  ╚═╝╚═╝  ╚═╝╚══════╝ ╚═════╝ ╚══════╝',
]
key_tile = [
    '█▀▀▀▀▀▀▀▀▀▀▀█   ',
    '█   █▀▀▀█   █   ',
    '█   █   ▀▀▀▀▀   ',
    '▀   ▀▀▀▀▀▀▀▀▀▀▀▀',
]


class Terminal:
    """Launch in a controlling terminal, with dimensions set before exec."""

    def __init__(self, directory, term='xterm-256color', rows=24, columns=80,
                 no_color=None, color_term=None):
        self.pending = b''
        self.reaped = False
        self.started = time.monotonic()
        self.pid, self.master = pty.fork()
        if self.pid == 0:
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack('HHHH', rows, columns, 0, 0))
            environment = dict(os.environ, EDITRC='/dev/null', LC_ALL='C',
                               XDG_STATE_HOME=str(Path(directory) / 'state'))
            for name, value in [('NO_COLOR', no_color), ('COLORTERM', color_term)]:
                environment.pop(name, None)
                if value is not None:
                    environment[name] = value
            if term is None:
                environment.pop('TERM', None)
            else:
                environment['TERM'] = term
            os.execve(exe, [exe], environment)

    def send(self, data):
        """Write keyboard bytes completely, preserving queued typeahead."""
        while data:
            data = data[os.write(self.master, data):]

    def through(self, marker):
        """Consume raw output through a marker with a bounded deadline."""
        deadline = time.monotonic() + 5
        while marker not in self.pending:
            remaining = deadline - time.monotonic()
            assert remaining > 0 and select.select([self.master], [], [], remaining)[0], self.pending
            chunk = os.read(self.master, 65536)
            assert chunk, self.pending
            self.pending += chunk
        end = self.pending.index(marker) + len(marker)
        result, self.pending = self.pending[:end], self.pending[end:]
        return result

    def prompt(self):
        """Wait for a prompt; logo glyphs cannot contain this ASCII marker."""
        return self.through(b'> ')

    def finish(self):
        """Exit and require canonical input, echo, signals, and status zero."""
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
        """Reap the child on assertions too, without leaving live CLI processes."""
        if not self.reaped:
            os.kill(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)
        os.close(self.master)


def frame_lines(data):
    """Remove terminal controls, retaining glyphs and leading centering spaces."""
    lines = ansi.sub(b'', data).decode('utf-8').replace('\r', '').splitlines()[:6]
    return [line[:60].rstrip() for line in lines]


def check_startup_version(output):
    """Require one unstyled version line immediately after the final logo."""
    version = b'briareos 0.2.0'
    assert output.count(version) == 1, output
    final = ansi.sub(b'', output.split(up)[-1]).replace(b'\r', b'')
    assert final.splitlines()[6] == version, final
    assert output.index(version) > output.rfind(show)


def check_key_frames(output, columns):
    """Check the approved artwork, terminal bounds, and rightward scrolling."""
    width = columns - 64  # 60 logo cells, three-cell gap, unused final column.
    previous = None
    for index, data in enumerate(output.split(up)):
        lines = ansi.sub(b'', data).decode('utf-8').replace('\r', '').splitlines()[:6]
        assert len(lines) == 6 and all(len(line) == columns - 1 for line in lines)
        assert all(line[60:63] == '   ' for line in lines)
        key = [line[63:] for line in lines]
        assert key[0] == key[5] == '▀' * width
        assert all(line.strip() for line in key)
        if index == 0:
            for row, tile in enumerate(key_tile, start=1):
                assert len(tile) == 16
                assert key[row] == (tile * ((width + 15) // 16))[:width]
        if previous is not None:
            for row in range(1, 5):
                assert key[row][1:] == previous[row][:-1], (index, row, key[row])
        previous = key


def lit_cells(data):
    """Read emitted foreground colors per non-space cell in the six logo rows."""
    cells = []
    lines = data.decode('utf-8').replace('\r', '').splitlines()[:6]
    for row, line in enumerate(lines):
        column = 0
        color = None
        for token in re.split(r'(\x1b\[[0-?]*[ -/]*[@-~])', line):
            if token.startswith('\x1b'):
                match = re.fullmatch(r'\x1b\[38;5;(\d+)m', token)
                if match:
                    color = int(match[1])
                elif token == '\x1b[39m':
                    color = None
                continue
            for glyph in token:
                if glyph != ' ' and column < 60:
                    cells.append((row, column, color))
                column += 1
    return cells


with tempfile.TemporaryDirectory() as directory:
    terminal = Terminal(directory)
    try:
        prefix = terminal.through(hide)
        flags = termios.tcgetattr(terminal.master)[3]
        assert flags & termios.ICANON and flags & termios.ISIG
        assert not flags & termios.ECHO
        output = prefix + terminal.prompt()
        check_startup_version(output)
        elapsed = time.monotonic() - terminal.started
        assert 1.0 <= elapsed < 4, elapsed
        assert output.count(hide) == output.count(show) == 1
        assert output.index(hide) < output.index(show)
        raw_frames = output.split(up)
        frames = [frame_lines(frame) for frame in raw_frames]
        assert len(frames) == 51 and frames[0] == frames[24] == frames[-1] == logo
        check_key_frames(output, 80)
        assert all(len(frame) == 6 for frame in frames)
        widths = [max(len(line.strip()) for line in frame) for frame in frames[:25]]
        assert widths[0] == widths[12] == widths[-1] == 60
        assert widths[6] == widths[18] == 1
        assert len(set(widths)) >= 6  # Visibly different widths, not repeated art.
        mirror = str.maketrans({'╔': '╗', '╗': '╔', '╚': '╝', '╝': '╚'})
        assert frames[12] == [line[::-1].translate(mirror) for line in logo]
        # All geometry is fixed after the turn. Inspect SGR at actual cells to
        # require a white highlight that crosses from the left edge to the right.
        assert all(b'\x1b[38;5;' not in frame for frame in raw_frames[:25])
        assert all(frame == logo for frame in frames[25:])
        peaks = []
        for frame in raw_frames[25:-1]:
            cells = lit_cells(frame)
            assert cells and all(color in {None, 231, 249, 250, 251, 252, 253}
                                 for _, _, color in cells)
            # The sweep must not recolor the whole logo or leave a tinted trail.
            # Most glyphs stay at the default foreground in every frame.
            assert sum(color is None for _, _, color in cells) > len(cells) / 2
            colored = {column for _, column, color in cells if color is not None}
            if colored:
                assert max(colored) - min(colored) <= 12, colored
            white = sorted({column for _, column, color in cells if color == 231})
            if white:
                peaks.append(sum(white) / len(white))
        assert len(peaks) >= 18 and peaks == sorted(peaks), peaks
        assert peaks[0] <= 1 and peaks[-1] >= 58, peaks
        middle = lit_cells(raw_frames[37])
        assert all(color is None for _, column, color in middle
                   if column < 24 or column > 36)
        assert any(column == 30 and color == 231 for _, column, color in middle)
        assert b'\x1b[38;5;' not in raw_frames[-1]
        assert b'\x1b[39m' + show in output
        assert b'[ERROR]' not in output
        terminal.send(b'loglevel\n')
        assert b'log level: info' in terminal.prompt()
        terminal.finish()
    finally:
        terminal.close()

    # Interrupt during the turn, require the normal logo and a usable prompt.
    terminal = Terminal(directory)
    try:
        prefix = terminal.through(up)
        terminal.send(b'\x03')
        output = prefix + terminal.prompt()
        check_startup_version(output)
        assert hide in output and show in output and b'[ERROR]' not in output
        assert frame_lines(output.split(up)[-1]) == logo
        terminal.send(b'loglevel\n')
        assert b'log level: info' in terminal.prompt()
        terminal.finish()
    finally:
        terminal.close()

    # Cancel during lighting too; no foreground styling may leak into the prompt.
    terminal = Terminal(directory)
    try:
        prefix = terminal.through(b'\x1b[38;5;')
        terminal.send(b'\x03')
        output = prefix + terminal.prompt()
        check_startup_version(output)
        assert show in output and b'[ERROR]' not in output
        final = output.split(up)[-1]
        assert frame_lines(final) == logo and b'\x1b[38;5;' not in final
        assert b'\x1b[39m' + show in final
        terminal.send(b'loglevel\n')
        assert b'log level: info' in terminal.prompt()
        terminal.finish()
    finally:
        terminal.close()

    # Typeahead during either phase must queue without echoing into the frames.
    for marker in [hide, b'\x1b[38;5;']:
        terminal = Terminal(directory)
        try:
            prefix = terminal.through(marker)
            terminal.send(b'loglevel\n')
            output = prefix + terminal.through(b'log level: info')
            check_startup_version(output)
            assert show in output and output.index(show) < output.index(b'loglevel')
            terminal.prompt()
            terminal.finish()
        finally:
            terminal.close()

    # Basic terminals and NO_COLOR still spin; advertised extended color enables
    # the sweep, including true-color terminals whose TERM lacks "256color".
    for settings, lighting in [(dict(term='xterm'), False),
                               (dict(no_color='1'), False),
                               (dict(no_color=''), True),
                               (dict(term='xterm', color_term='truecolor'), True),
                               (dict(term='xterm', color_term='24bit'), True)]:
        terminal = Terminal(directory, **settings)
        try:
            output = terminal.prompt()
            check_startup_version(output)
            assert output.count(up) == (50 if lighting else 24)
            assert (b'\x1b[38;5;' in output) == lighting
            assert frame_lines(output.split(up)[-1]) == logo
            check_key_frames(output, 80)
            terminal.finish()
        finally:
            terminal.close()

    # Fill the available width, including partial tiles; never enter the final
    # terminal column. Both artworks now fit a seven-row terminal including the
    # prompt; no key is drawn unless a full tile fits beside the logo.
    for settings in [dict(columns=81), dict(columns=96), dict(columns=120),
                     dict(columns=200), dict(rows=7)]:
        terminal = Terminal(directory, **settings)
        try:
            output = terminal.prompt()
            check_startup_version(output)
            check_key_frames(output, settings.get('columns', 80))
            assert b'[ERROR]' not in output
            terminal.finish()
        finally:
            terminal.close()
    for settings in [dict(columns=61), dict(columns=79)]:
        terminal = Terminal(directory, **settings)
        try:
            output = terminal.prompt()
            check_startup_version(output)
            assert output.count(up) == 50 and b'\x1b[7A' not in output
            assert '▄'.encode() not in output and '▀'.encode() not in output
            assert frame_lines(output.split(b'\x1b[6A')[-1]) == logo
            terminal.finish()
        finally:
            terminal.close()

    # Unsupported output/geometry prints the original art without redraw codes.
    for settings in [dict(term='dumb'), dict(term=''), dict(term=None),
                     dict(columns=60), dict(columns=40), dict(rows=6),
                     dict(rows=0, columns=0)]:
        terminal = Terminal(directory, **settings)
        try:
            output = terminal.prompt()
            check_startup_version(output)
            assert frame_lines(output) == logo
            assert hide not in output and up not in output and show not in output
            terminal.finish()
        finally:
            terminal.close()

    environment = dict(os.environ, TERM='xterm', XDG_STATE_HOME=str(Path(directory) / 'state'))
    for options in [[], ['--batch'], ['--script', '-'], ['--help'], ['--version']]:
        result = subprocess.run([exe, *options], input='loglevel\n', text=True,
                                capture_output=True, env=environment, timeout=5)
        assert result.returncode == 0 and '\x1b' not in result.stdout
        assert '██' not in result.stdout
        if options != ['--version']:
            assert 'briareos 0.2.0' not in result.stdout

    # Terminal input with redirected stdout retains the unanimated original logo.
    master, slave = pty.openpty()
    process = None
    try:
        process = subprocess.Popen([exe], stdin=slave, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, env=environment)
        os.write(master, b'loglevel\nexit\n')
        output, diagnostic = process.communicate(timeout=5)
        assert process.returncode == 0 and b'[ERROR]' not in diagnostic
        assert frame_lines(output) == logo and b'log level: info' in output
        check_startup_version(output)
        assert hide not in output and up not in output and show not in output
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
        os.close(slave)

    # A failed redirected output remains a checked CLI error with no TTY changes.
    master, slave = pty.openpty()
    process = None
    try:
        with open('/dev/full', 'wb') as full:
            process = subprocess.Popen([exe], stdin=slave, stdout=full,
                                       stderr=subprocess.PIPE, env=environment)
            _, diagnostic = process.communicate(timeout=5)
        assert process.returncode == 1 and b'failed to write command output' in diagnostic
        required = termios.ICANON | termios.ECHO | termios.ISIG
        assert termios.tcgetattr(master)[3] & required == required
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
        os.close(slave)

print('CLI spinning startup splash and lighting integration: PASSED')
PY
