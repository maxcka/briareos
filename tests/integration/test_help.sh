#!/bin/bash
# Keep the command reference compact while exercising complete detailed pages.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')
commands = ['load', 'print', 'symbols', 'read', 'decode', 'sysreg', 'disassemble',
            'cfg', 'loglevel', 'exit', 'help']


def run(text, *options, environment=None):
    """Capture results separately from diagnostics, without loading an image."""
    return subprocess.run([exe, *options], input=text, text=True,
                          capture_output=True, env=environment, timeout=5)


result = run('help\n')
assert result.returncode == 0 and result.stderr == '', result
compact = result.stdout
assert compact.startswith('Commands:\n')
rows = [line for line in compact.splitlines() if line.startswith('  ')]
assert len(rows) == len(commands), rows
assert [line.split()[0] for line in rows] == commands
# Descriptions share a column, and each command occupies exactly one short row.
for line in rows:
    assert re.fullmatch(r'  [a-z]+ +[A-Z].+', line), line
    assert line[15].isupper() and len(line) <= 80, line
assert 'Use help <command> for details, or help usage for general guidance.' in compact
for guidance in ['Ctrl-C', '4096', 'Tab completes', 'quoting', 'less', '.inst']:
    assert guidance not in compact, compact

# Every public command has its own independently addressable page before load.
for command in commands:
    result = run(f'help {command}\n')
    assert result.returncode == 0 and result.stderr == '', result
    assert result.stdout.startswith(command + ' - '), result.stdout
    assert f'Usage: {command}' in result.stdout and 'Example' in result.stdout
    assert result.stdout.endswith('\n')
result = run('help load\n')
assert 'regular ET_EXEC/ET_DYN file' in result.stdout
assert '512 MiB' in result.stdout and '128 MiB' in result.stdout
assert 'no runtime load bias or relocations' in result.stdout
assert 'load --raw <filename> <base>' in result.stdout
assert 'Use numeric inspection addresses.' in result.stdout
result = run('help symbols\n')
assert 'Long interactive listings open in less' in result.stdout
assert 'Use / to search and q to quit.' in result.stdout
result = run('help disassemble\n')
assert 'whole recorded extent' in result.stdout and 'larger than 256' in result.stdout
assert 'scan all remaining' in result.stdout
assert 'Scan 1..256 instructions linearly' in result.stdout
assert 'Count measures instructions; symbol offsets measure bytes.' in result.stdout
assert 'disassemble main+0x10 4' in result.stdout
result = run('help cfg\n')
assert 'Range: 1..4096, default 256.' in result.stdout
assert 'distinct instruction fetch attempts' in result.stdout
assert 'possible continuation' in result.stdout and 'unresolved' in result.stdout
assert 'cfg <vaddr|symbol> [instruction_limit] [--graph]' in result.stdout
assert 'cfg main --graph' in result.stdout and 'UTF-8 diagram' in result.stdout
result = run('help sysreg\n')
assert 'sysreg <name|selector> [value]' in result.stdout
assert 'Works without a loaded image.' in result.stdout
assert 'sysreg VBAR_EL3 0x0e098000' in result.stdout
assert 'Tab completes known register names' in result.stdout
assert '\nLook up a register\n  ' in result.stdout
assert '\nInspect a value\n  ' in result.stdout
assert '\nRegister help\n  help sysreg vbar_el3' in result.stdout
assert 'help sysreg isr_el1' in result.stdout and 'help sysreg esr_el3' in result.stdout
assert 'help sysreg spsel' in result.stdout
assert 'help sysreg scr_el3' in result.stdout
result = run('help sysreg vbar_el3\n')
assert result.returncode == 0 and result.stderr == '', result
vbar = result.stdout
assert vbar.startswith('VBAR_EL3 - Vector Base Address Register for Exception Level 3\n')
assert "start address of EL3's exception vector table" in vbar
assert '2 KiB-aligned, so bits [10:0] must be zero' in vbar
assert 'Lower AArch64 (64-bit execution)' in vbar
assert 'Lower AArch32 (32-bit execution)' in vbar
assert "Otherwise use EL1's state." in vbar
assert 'sysreg vbar_el3 0xe095800' in vbar and '0xe095c00 (+0x400)' in vbar
for selector in ['VBAR_EL3', 's3_6_c12_c0_0']:
    result = run(f'help sysreg {selector}\n')
    assert result.returncode == 0 and result.stdout == vbar and result.stderr == '', result
spsel = run('help sysreg spsel\n')
assert spsel.returncode == 0 and spsel.stderr == '', spsel
assert spsel.stdout.startswith('SPSel - Stack Pointer Select\n'), spsel
for excerpt in ('PSTATE.SP', 'RES0 [63:1]', 'EL1        | SP_EL0    | SP_EL1',
                'EL2        | SP_EL0    | SP_EL2', 'EL3        | SP_EL0    | SP_EL3',
                'sysreg spsel 1'):
    assert excerpt in spsel.stdout, spsel
for selector in ('SPSEL', 's3_0_c4_c2_0'):
    result = run(f'help sysreg {selector}\n')
    assert result.returncode == 0 and result.stdout == spsel.stdout and result.stderr == '', result
for name, selector, title, excerpts in [
    ('isr_el1', 's3_0_c12_c1_0', 'Interrupt Status Register',
     ['A  [8]   SError pending', 'I  [7]   IRQ pending', 'F  [6]   FIQ pending',
      'sysreg isr_el1 0x100']),
    ('esr_el3', 's3_6_c5_c2_0', 'Exception Syndrome Register',
     ['EC   [31:26]', 'ISS  [24:0]', 'ISS2 [55:32]', 'sysreg esr_el3 0x5e000000']),
    ('scr_el3', 's3_6_c1_c1_0', 'Secure Configuration Register',
     ['NS  [0]', 'NSE [62]', '0  |  0 | Secure', '0  |  1 | Non-secure',
      '1  |  0 | Reserved', '1  |  1 | Realm', 'FEAT_SEL2',
      'sysreg scr_el3 0x531', 'Bits [5:4] are reserved ones']),
]:
    result = run(f'help sysreg {name}\n')
    assert result.returncode == 0 and result.stderr == '', result
    page = result.stdout
    assert page.startswith(f'{name.upper()} - {title}'), page
    assert all(excerpt in page for excerpt in excerpts), page
    for alias in (name.upper(), selector):
        result = run(f'help sysreg {alias}\n')
        assert result.returncode == 0 and result.stdout == page and result.stderr == '', result

# The SCR_EL3 page describes every field the value inspector displays.
scr_help = run('help sysreg scr_el3\n').stdout
scr_value = run('sysreg scr_el3 0x531\n')
assert scr_value.returncode == 0 and scr_value.stderr == '', scr_value
decoded_fields = set(re.findall(r'^  (\w+) \[(\d+)\] = [01]', scr_value.stdout, re.M))
help_fields = set(re.findall(r'^  (\w+) +\[(\d+)\]', scr_help, re.M))
assert decoded_fields and decoded_fields == help_fields, (decoded_fields, help_fields)
assert set(re.findall(r'^  (\w+) \[\d+\] = 1', scr_value.stdout, re.M)) == {'NS', 'RW', 'HCE'}

esr = run('help sysreg esr_el3\n').stdout
classes = dict(re.findall(r'^  (0x[0-9a-f]{2})  (.+)$', esr, re.M))
assert '(value >> 26) & 0x3f' in esr and 'reserved' in esr, esr
assert 'SMC' in classes['0x17'] and 'AArch64' in classes['0x17'], classes
assert 'Instruction Abort' in classes['0x20'] and 'lower EL' in classes['0x20'], classes
assert 'Data Abort' in classes['0x25'] and 'EL3' in classes['0x25'], classes
assert 'SError' in classes['0x2f'], classes
result = run('help print\n')
assert 'Mappings include code and data.' in result.stdout and 'R/W/X' in result.stdout
assert 'range ends are exclusive' in result.stdout
result = run('help read\n')
assert '0..256, default 4' in result.stdout and 'one mapped segment' in result.stdout
assert 'read <vaddr|symbol> [num] [--u16|--u32|--u64]' in result.stdout
assert 'num counts values (default 1)' in result.stdout
assert 'little-endian unsigned value' in result.stdout

# Global guidance is a separate complete page, with no interactive decorations.
usage = run('help usage\n')
assert usage.returncode == 0 and usage.stderr == ''
for section in ['Input and quoting', 'Addresses and counts', 'Terminal controls',
                'Paging', 'Batch mode and diagnostics']:
    assert section in usage.stdout, (section, usage.stdout)
assert '4096' in usage.stdout and 'Ctrl-C' in usage.stdout and 'Ctrl-D' in usage.stdout
assert 'symbol+offset' in usage.stdout and '--script FILE' in usage.stdout
assert 'Help -' not in usage.stdout and 'q quit' not in usage.stdout

# Rejected topics/arity write no page, and subsequent commands remain usable.
for command, diagnostic in [
    ('help missing', 'unknown help topic'),
    ('help ""', 'unknown help topic'),
    ('help Decode', 'unknown help topic'),
    ('help next', 'unknown help topic'),
    ('help function', 'unknown help topic'),
    ('help usage extra', 'usage: help [command|usage]'),
    ('help decode extra', 'usage: help [command|usage]'),
    ('help sysreg vbar_el3 extra', 'usage: help [command|usage]'),
    ('help sysreg unknown', "no sysreg help page for 'unknown'; use help sysreg"),
    ('help sysreg spsr_el3', "no sysreg help page for 'spsr_el3'; use help sysreg"),
]:
    result = run(command + '\nloglevel\n')
    assert result.returncode == 1 and result.stdout == 'log level: info\n', result
    assert result.stderr.count('[ERROR]') == 1, result.stderr
    assert diagnostic in result.stderr, result.stderr
fixture = repo / 'tests/data/valid/disassemble_sample.elf'
result = run(f'load {fixture}\nhelp missing\nhelp decode\ndecode main\n')
assert result.returncode == 1 and result.stdout.endswith('stp x29, x30, [sp, #-0x10]!\n')

# Startup help retains its options and uses the same compact command reference.
result = run('', '--help')
assert result.returncode == 0 and result.stderr == ''
assert 'Usage: briareos' in result.stdout and result.stdout.endswith(compact)

# A failing viewer on PATH must never affect batch or script help output.
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    fake = root / 'less'
    fake.write_text('#!/bin/sh\nexit 3\n')
    fake.chmod(0o755)
    environment = dict(os.environ, PATH=directory)
    for options in [(), ('--batch',), ('--script', '-')]:
        result = run('help usage\n', *options, environment=environment)
        assert result.returncode == 0 and result.stdout == usage.stdout and result.stderr == ''
    script = root / 'commands.txt'
    script.write_text('help usage\n')
    result = run('', '--script', str(script), environment=environment)
    assert result.returncode == 0 and result.stdout == usage.stdout and result.stderr == ''

print('CLI compact and detailed help integration: PASSED')
PY
