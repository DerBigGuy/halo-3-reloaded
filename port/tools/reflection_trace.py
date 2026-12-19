#!/usr/bin/env python3
"""port/sdk/d3d/reflection_trace.glsl -> reflection_trace_spirv.h: its functions without the entry point, for
vulkan_spirv_patch_reflections to add to a shader. Needs glslangValidator and spirv-opt (the Vulkan SDK)."""
import pathlib, struct, subprocess, tempfile

here = pathlib.Path(__file__).resolve().parent.parent / "sdk" / "d3d"
with tempfile.TemporaryDirectory() as folder:
    spv = pathlib.Path(folder) / "trace.spv"
    subprocess.run(["glslangValidator", "--quiet", "--target-env", "vulkan1.3", "-S", "frag", "-g0", "-o", str(spv),
                    str(here / "reflection_trace.glsl")], check=True)
    subprocess.run(["spirv-opt", "--strip-debug", str(spv), "-o", str(spv)], check=True)
    data = spv.read_bytes()
words = struct.unpack("<%dI" % (len(data) // 4), data)
ops, i = [], 5
while i < len(words):
    n = words[i] >> 16
    ops.append((words[i] & 0xffff, words[i:i + n]))
    i += n
entry = next(o for op, o in ops if op == 15)[2]
imported = next(o for op, o in ops if op == 11)[1]
notes, types, functions, current = [], [], [], None
interface = set()
for op, o in ops:
    if op in (71, 72):
        notes.append(o)
    elif 19 <= op <= 39 or 41 <= op <= 46:
        types.append(o)
    elif op == 59 and current is None:
        if o[3] == 2:
            types.append(o)
            block = o[2]
        else:
            interface.add(o[2])
    elif op == 54:
        current = [o]
        functions.append(current)
    elif current is not None:
        current.append(o)
notes = [o for o in notes if o[1] not in interface]
trace, blur = [o[3] for f in functions if f[0][2] == entry for o in f if o[0] & 0xffff == 57]
body = [o for f in functions if f[0][2] != entry for o in f]


def literals(o):
    """The words of an instruction that are not ids (the opcode's word is 0)."""
    op, n = o[0] & 0xffff, len(o)
    table = {71: range(2, n), 72: range(2, n), 21: range(2, n), 22: range(2, n), 23: [3], 32: [2], 43: range(3, n),
             39: [2], 59: [3], 54: [3], 12: [4], 61: range(4, n), 62: range(3, n), 79: range(5, n), 81: range(4, n),
             82: range(5, n), 246: range(3, n), 247: [2], 250: range(4, n)}
    plain = {19, 20, 28, 29, 30, 33, 41, 42, 44, 55, 56, 57, 65, 66, 80, 124, 169, 245, 248, 249, 253, 254, 255}
    assert op in table or op in plain or 109 <= op <= 112 or 126 <= op <= 200, "opcode %d: say which words are ids" % op
    return {0} | set(table.get(op, []))


lines = ["// Generated from reflection_trace.glsl by port/tools/reflection_trace.py -- do not edit by hand.", "#pragma once",
         "#include <stdint.h>", "", "static const uint32_t k_reflection_trace_bound = %uu;" % words[3],
         "static const uint32_t k_reflection_trace_function = %uu;" % trace,
         "static const uint32_t k_reflection_blur_function = %uu;" % blur,
         "static const uint32_t k_reflection_trace_block = %uu;" % block,
         "static const uint32_t k_reflection_trace_import = %uu; // GLSL.std.450" % imported]
for name, part in (("notes", notes), ("types", types), ("body", body)):
    flat = [w for o in part for w in o]
    lines.append("static const uint32_t k_reflection_trace_%s[] = {" % name)
    lines += ["    " + " ".join("0x%08xu," % w for w in flat[k:k + 8]) for k in range(0, len(flat), 8)]
    lines.append("};")
    ids = [k not in literals(o) for o in part for k in range(len(o))]
    bits = [sum(ids[k + b] << b for b in range(min(32, len(ids) - k))) for k in range(0, len(ids), 32)]
    lines.append("static const uint32_t k_reflection_trace_%s_ids[] = { // a bit a word: 1 an id" % name)
    lines += ["    " + " ".join("0x%08xu," % w for w in bits[k:k + 8]) for k in range(0, len(bits), 8)]
    lines.append("};")
(here / "reflection_trace_spirv.h").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
print("notes %d, types %d, body %d instructions" % (len(notes), len(types), len(body)))
