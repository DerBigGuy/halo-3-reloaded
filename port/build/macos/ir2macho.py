#!/usr/bin/env python3
"""Retarget textual LLVM IR emitted for a Microsoft target (MS C++ ABI, LLP64) to Mach-O.

The game code needs the MS C++ ABI and a 4-byte `long`; clang only offers that for windows-msvc triples, whose object
format cannot be Mach-O (the -macho suffix forces Darwin's LP64). This script strips the guest triple, data layout, and
COMDATs so clang can lower the IR for the corresponding Apple architecture.
Usage: ir2macho.py in.ll out.ll [--weak symbols.txt] [libc-map ...]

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
    # LLVM adds the Mach-O underscore to IR symbols. File-scope assembly still carries their guest spellings.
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


# LLVM's win64cc selects the Microsoft calling convention for both x86_64 and ARM64. Make it explicit before lowering
# for Darwin, where the default convention differs. Intrinsics and inline asm keep the default.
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


FUSED_CALL = re.compile(
    rf'^  (%\S+) = (?:tail |notail )?call {FMF}(float|double|<\d+ x (?:float|double)>) '
    r'@llvm\.fmuladd\.[\w.]+\((.*)\)(?: #\d+)?(, !.*)?$'
)
FP_FLAGS = re.compile(r'( = (?:fadd|fsub|fmul|fdiv|frem|fneg) )(' + FMF + r')')
FLOAT_TO_INT = re.compile(
    r'^  (%\S+) = (fptosi|fptoui) (float|double|<\d+ x (?:float|double)>) (.+?) to '
    r'(i(?:8|16|32|64)|<\d+ x i(?:8|16|32|64)>)(, !.*)?$'
)


def split_multiply_add(line, index):
    match = FUSED_CALL.fullmatch(line)
    if not match:
        raise ValueError(f'Unsupported fused multiply-add: {line}')
    result, fp_type, arguments, metadata = match.groups()
    prefix = fp_type + ' '
    first, second, addend = re.split(', (?=' + re.escape(prefix) + ')', arguments)
    product = f'%port.fmul.{index}'
    return [
        f'  {product} = fmul {first}, {second[len(prefix):]}{metadata or ""}',
        f'  {result} = fadd {fp_type} {product}, {addend[len(prefix):]}{metadata or ""}',
    ]


def windows_float_to_int(line, index):
    match = FLOAT_TO_INT.fullmatch(line)
    if not match:
        raise ValueError(f'Unsupported Windows float-to-integer conversion: {line}')
    result, opcode, float_type, value, result_type, metadata = match.groups()
    lanes = float_type.split()[0][1:] if float_type.startswith('<') else None
    fp_type = float_type.split()[-1].rstrip('>')
    int_type = result_type.split()[-1].rstrip('>')
    unsigned = opcode == 'fptoui'
    width = 64 if int_type == 'i64' or (unsigned and int_type == 'i32' and not lanes) else 32

    # LLVM can still combine adjacent casts into vector IR with both vectorizers disabled.
    def shaped_type(element):
        return f'<{lanes} x {element}>' if lanes else element

    def constant(element, value):
        return f'splat ({element} {value})' if lanes else value

    element_int = f'i{width}'
    intermediate = shaped_type(element_int)
    mask_type = shaped_type('i1')
    minimum = constant(element_int, -(1 << (width - 1)))
    upper = constant(fp_type, {32: '0x41E0000000000000', 64: '0x43E0000000000000'}[width])
    lower = constant(fp_type, {32: '0xC1E0000000000000', 64: '0xC3E0000000000000'}[width])
    name = f'%port.cvt.{index}'
    instructions = []

    def signed_conversion(operand, name, output):
        # CVTT returns the signed minimum on overflow and NaN. The select also
        # masks LLVM's poison from fptosi on these inputs.
        instructions.extend([
            f'{name}.lower = fcmp oge {float_type} {operand}, {lower}',
            f'{name}.upper = fcmp olt {float_type} {operand}, {upper}',
            f'{name}.valid = and {mask_type} {name}.lower, {name}.upper',
            f'{name}.raw = fptosi {float_type} {operand} to {intermediate}',
            f'{output} = select {mask_type} {name}.valid, {intermediate} {name}.raw, {intermediate} {minimum}',
        ])

    if unsigned and (int_type == 'i64' or (lanes and int_type == 'i32')):
        # For unsigned i64 and packed unsigned i32, SSE2 masks in a second
        # signed conversion after subtracting 2^(width-1) from the input.
        signed_conversion(value, name, f'{name}.low')
        instructions.append(f'{name}.shifted = fsub {float_type} {value}, {upper}')
        signed_conversion(f'{name}.shifted', f'{name}.high', f'{name}.converted_high')
        instructions.extend([
            f'{name}.mask = ashr {intermediate} {name}.low, {constant(element_int, width - 1)}',
            f'{name}.masked = and {intermediate} {name}.converted_high, {name}.mask',
            f'{result} = or {intermediate} {name}.low, {name}.masked',
        ])
    elif element_int == int_type:
        signed_conversion(value, name, result)
    else:
        narrowed = f'{name}.converted'
        packing_type = intermediate
        signed_conversion(value, name, narrowed)
        if lanes and (int_type == 'i8' or (int_type == 'i16' and not unsigned and int(lanes) > 2)):
            # SSE2 packed stores convert to signed dwords first. Two signed
            # bytes use a word shuffle before PACKSSWB. Unsigned bytes use
            # two PACKUSWB instructions. Wider signed stores use signed packing.
            if int_type == 'i8' and (unsigned or lanes == '2'):
                element_int = 'i16'
                packing_type = shaped_type(element_int)
                instructions.append(f'{name}.words = trunc {intermediate} {narrowed} to {packing_type}')
                narrowed = f'{name}.words'
            magnitude = 1 << (int(int_type[1:]) - (not unsigned))
            lo = constant(element_int, 0 if unsigned else -magnitude)
            hi = constant(element_int, magnitude - 1)
            instructions.extend([
                f'{name}.below = icmp slt {packing_type} {narrowed}, {lo}',
                f'{name}.min = select {mask_type} {name}.below, {packing_type} {lo}, {packing_type} {narrowed}',
                f'{name}.above = icmp sgt {packing_type} {name}.min, {hi}',
                f'{name}.clamped = select {mask_type} {name}.above, {packing_type} {hi}, {packing_type} {name}.min',
            ])
            narrowed = f'{name}.clamped'
            if unsigned:
                # The second PACKUSWB reads the first one's packed bytes as
                # signed words. A positive high byte fills the low byte unless
                # its sign bit is set, in which case the output is zero.
                wide = f'{name}.converted'
                instructions.extend([
                    f'{name}.high_nonzero = icmp sge {intermediate} {wide}, {constant("i32", 1 << 16)}',
                    f'{name}.high_negative = icmp sge {intermediate} {wide}, {constant("i32", 1 << 23)}',
                    f'{name}.from_high = select {mask_type} {name}.high_negative, {packing_type} {lo}, {packing_type} {hi}',
                    f'{name}.packed = select {mask_type} {name}.high_nonzero, {packing_type} {name}.from_high, {packing_type} {narrowed}',
                ])
                narrowed = f'{name}.packed'
        instructions.append(f'{result} = trunc {packing_type} {narrowed} to {result_type}')
    return [f'  {instruction}{metadata or ""}' for instruction in instructions]


def convert(text: str) -> str:
    arm64 = re.search(r'^target triple = "(?:aarch64|arm64)-', text, re.M) is not None
    out = []
    for index, line in enumerate(text.split('\n')):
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
        if arm64:
            # Clang's float-control and optimize pragmas can re-enable contraction.
            if '@llvm.fmuladd.' in line:
                if not line.startswith('declare '):
                    out.extend(split_multiply_add(line, index))
                continue
            if ' = fptosi ' in line or ' = fptoui ' in line:
                out.extend(windows_float_to_int(line, index))
                continue
            line = FP_FLAGS.sub(lambda m: m[1] + ''.join(
                flag + ' ' for flag in m[2].split() if flag not in ('contract', 'fast')
            ), line, count=1)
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
