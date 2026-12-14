#!/usr/bin/env python3
"""Retarget textual LLVM IR emitted for x86_64-pc-windows-msvc-elf (MS C++ ABI, LLP64) to Mach-O.

The game code needs the MS C++ ABI and a 4-byte `long`; clang only offers that for windows-msvc triples, whose object
format cannot be Mach-O (the -macho suffix forces Darwin's LP64). The frontend therefore emits IR for the ELF triple and
this script strips what Mach-O cannot express (the triple/datalayout, COMDATs) so `clang -x ir --target=x86_64-apple-macos`
can lower it. Usage: ir2macho.py in.ll out.ll [--weak symbols.txt] [libc-map ...]

With a libc map ("old new" per line: port/sdk/runtime/ms_libc_linux64.map) the game's references to host libc/libm
functions are renamed foo -> __ms_foo, the Win64 ms_abi forwarders (libc_msabi_macos.c): the Linux build does the same
with llvm-objcopy at link time (elf-names.sh).
"""
import re
import sys

COMDAT_DEF = re.compile(r'^\$(?:"[^"]*"|[^\s=]+)\s*=\s*comdat\s+\w+\s*$')
SECTION = re.compile(r'section "([^",]*)"')
COMDAT_REF = re.compile(r',?\s+comdat(?:\(\$(?:"[^"]*"|[^)\s]+)\))?(?=[,\s{]|$)')
ASM_SYMBOL = r'(?:\\22[^"]+?\\22|[\w.$]+)'
ASM_ALIAS = re.compile(r'^(module asm "(?:\\09)?\.(?:globl|set) )(' + ASM_SYMBOL + r')(?:, (' + ASM_SYMBOL + r'))?')


def fix_asm_alias(line: str) -> str:
    # LLVM adds the Mach-O underscore to IR symbols. File-scope assembly still carries their ELF spellings.
    def macho_symbol(name):
        return r'\22_' + name[3:] if name.startswith(r'\22') else '_' + name

    def replace(match):
        directive, name, target = match.groups()
        return directive + macho_symbol(name) + (', ' + macho_symbol(target) if target else '')

    return ASM_ALIAS.sub(replace, line)


def fix_section(line: str) -> str:
    # Mach-O section specifiers are "SEGMENT,section" with a section name of at most 16 characters.
    seg = '__TEXT' if line.startswith(('define', 'declare')) else '__DATA'

    def repl(m):
        if m.group(1) == 'llvm.metadata':
            return m.group(0)
        name = re.sub(r'[^A-Za-z0-9_.]', '_', m.group(1)).lstrip('.')[:16] or 'port'
        attrs = ',regular,pure_instructions' if seg == '__TEXT' else ''
        return 'section "%s,%s%s"' % (seg, name, attrs)
    return SECTION.sub(repl, line)


def load_map(path):
    names = {}
    for line in open(path):
        parts = line.split()
        if len(parts) == 2 and not line.startswith('#'):
            names[parts[0]] = parts[1]
    return names


def rename_libc(text: str, names) -> str:
    pattern = re.compile(r'@(' + '|'.join(re.escape(n) for n in sorted(names, key=len, reverse=True)) + r')(?![\w.$@?])')
    return pattern.sub(lambda m: '@' + names[m.group(1)], text)


# The windows-msvc triple's default calling convention is Win64, so the IR leaves it implicit; the Apple triple's is
# System V. Every game function and call gets win64cc spelled out (intrinsics and inline asm keep the default).
LINKAGE = r'(?:(?:private|internal|available_externally|linkonce_odr|linkonce|weak_odr|weak|common|appending|extern_weak|external|dso_local|dso_preemptable|default|hidden|protected) )*'
EXPLICIT_CC = r'(?!(?:ccc|fastcc|coldcc|win64cc|x86_\w+cc|preserve_\w+cc|swiftcc|cc \d+)\b)'
DEFINE = re.compile(r'^(define |declare )(' + LINKAGE + r')')
FMF = r'(?:(?:nnan|ninf|nsz|arcp|contract|afn|reassoc|fast) )*'
CALL = re.compile(r'\b((?:tail |musttail |notail )?call )(' + FMF + r')')


HAS_CC = re.compile(r'\b(?:ccc|fastcc|coldcc|win64cc|x86_\w+cc|preserve_\w+cc|swiftcc|cc \d+)\b')


def win64(line: str) -> str:
    if line.startswith(('define ', 'declare ')):
        head = line.split('(')[0]
        if '@llvm.' in head or HAS_CC.search(head):
            return line
        return DEFINE.sub(lambda m: m.group(1) + m.group(2) + 'win64cc ', line, count=1)
    if ' call ' in line and '@llvm.' not in line and ' asm ' not in line:
        head = line.split(' call ')[0 + 1].split('(')[0] if False else line[line.index(' call ') :].split('(')[0]
        if HAS_CC.search(head):
            return line
        return CALL.sub(lambda m: m.group(1) + m.group(2) + 'win64cc ', line, count=1)
    return line


def weaken(text: str, symbols) -> str:
    """Makes the definitions of `symbols` weak: ld64 has no --allow-multiple-definition (the Linux link's way of
    letting the decompilation define a name twice), but a weak definition yields to a strong one and coalesces with
    another weak one. build.sh weakens every definition but the first (link order) that ld reports as a duplicate."""
    if not symbols:
        return text
    out = []
    for line in text.split('\n'):
        if line.startswith('define '):
            m = re.match(r'^define .*?@(?:"([^"]+)"|([\w.$]+))\(', line)
            if m and (m.group(1) or m.group(2)) in symbols:
                line = 'define weak ' + line[len('define '):]
                line = re.sub(r'^define weak (?:(?:internal|linkonce_odr|weak_odr|external|private|linkonce|dso_local) )+', 'define weak ', line)
        elif line.startswith('@'):
            m = re.match(r'^@(?:"([^"]+)"|([\w.$]+)) = ', line)
            if m and (m.group(1) or m.group(2)) in symbols and ' external ' not in line.split('global')[0] + ' ':
                head = m.group(0)
                rest = line[len(head):]
                if not rest.startswith(('external ', 'weak ')):
                    rest = re.sub(r'^(?:(?:internal|linkonce_odr|weak_odr|private|linkonce|dso_local) )+', '', rest)
                    line = head + 'weak ' + rest
        out.append(line)
    return '\n'.join(out)


def convert(text: str) -> str:
    out = []
    for line in text.split('\n'):
        if line.startswith('target triple') or line.startswith('target datalayout'):
            continue
        if COMDAT_DEF.match(line):
            continue
        if 'comdat' in line:
            line = COMDAT_REF.sub('', line)
        line = win64(line)
        if 'section "' in line:
            line = fix_section(line)
        if line.startswith('module asm '):
            line = fix_asm_alias(line)
        out.append(line)
    return '\n'.join(out)


if __name__ == '__main__':
    args = sys.argv[1:]
    weak = set()
    if '--weak' in args:
        i = args.index('--weak')
        weak = {l.strip() for l in open(args[i + 1]) if l.strip()}
        del args[i:i + 2]
    with open(args[0], encoding='utf-8', errors='surrogateescape') as f:
        data = f.read()
    text = weaken(convert(data), weak)
    names = {}
    for path in args[2:]:
        names.update(load_map(path))
    if names:
        text = rename_libc(text, names)
    with open(args[1], 'w', encoding='utf-8', errors='surrogateescape') as f:
        f.write(text)
