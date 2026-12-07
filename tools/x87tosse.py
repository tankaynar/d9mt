"""Translate RenderWare's straight-line x87 routines (from llvm-objdump AT&T output)
into scalar-SSE equivalents, instruction by instruction, preserving the exact order
of memory accesses and arithmetic (so results match x87 in single-precision mode).

The x87 register stack is tracked at translation time and mapped onto xmm registers;
fxch becomes a free rename. Only the x87 forms used in _rwcseg are supported; anything
else raises an error so nothing is silently mistranslated.

Usage: python3 x87tosse.py rwcseg.s <mode> > out.s
  mode = i386  : 32-bit output for patching the game (original GPR code kept verbatim)
  mode = x64   : FP core only, with 64-bit pointer registers, for the test harness
"""
import re, sys

FUNCS = [  # (name, start, end_inclusive_ret)
    ("rw_xform_points",  0x857000, 0x85707e),
    ("rw_xform_vectors", 0x85707f, 0x8570ee),
    ("rw_xform_point",   0x8570ef, 0x85715f),
    ("rw_xform_vector",  0x857160, 0x8571c1),
    ("rw_matmul_a",      0x8571c4, 0x85729f),
    ("rw_matmul_b",      0x8572a0, 0x857402),
]

LINE = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*?)\s*(?:<.*>)?\s*(?:#.*)?$')


def parse(path):
    ins = []
    for l in open(path):
        m = LINE.match(l)
        if m:
            ins.append((int(m.group(1), 16), m.group(2), m.group(3).strip()))
    return ins


def st_index(op):
    if op == '%st':
        return 0
    m = re.fullmatch(r'%st\((\d)\)', op)
    if not m:
        raise ValueError("bad st operand " + op)
    return int(m.group(1))


def to64(text):
    # pointer registers become 64-bit in the harness; counters stay 32-bit
    # (any register used as a memory base, plus pointer bumps of eax/ebx/edx)
    text = re.sub(r'\(%e(ax|bx|cx|dx|si|di)\)', r'(%r\1)', text)
    text = re.sub(r'%e(ax|bx|dx|si|di)\b', r'%r\1', text)
    return text


def translate(ins, start, end, mode):
    body = [i for i in ins if start <= i[0] <= end]
    targets = set()
    for a, op, args in body:
        if op.startswith('j'):
            targets.add(int(args.split()[0], 16))
    stack = []            # stack[0] = st(0) -> xmm index
    free = list(range(8))
    out = []
    first_fp = min(a for a, op, _ in body if op.startswith('f'))
    last_fp = max(a for a, op, _ in body if op.startswith('f') or op.startswith('j'))
    max_used = 0

    def reg(i):
        return '%%xmm%d' % stack[i]

    def mem(m):
        return to64(m) if mode == 'x64' else m

    for a, op, args in body:
        if a in targets:
            if stack:
                raise ValueError("x87 stack not empty at label %x" % a)
            out.append('L_%x:' % a)
        is_core = first_fp <= a <= last_fp
        if op == 'flds':
            r = free.pop(0); stack.insert(0, r); max_used = max(max_used, r + 1)
            out.append('movss %s, %%xmm%d' % (mem(args), r))
        elif op == 'fmuls':
            out.append('mulss %s, %s' % (mem(args), reg(0)))
        elif op == 'fadds':
            out.append('addss %s, %s' % (mem(args), reg(0)))
        elif op in ('fmul', 'fadd'):
            src, dst = [s.strip() for s in args.split(',')]
            s, d = st_index(src), st_index(dst)
            if d != 0:
                raise ValueError("unsupported %s %s at %x" % (op, args, a))
            out.append('%sss %s, %s' % (op[1:], reg(s), reg(0)))
        elif op in ('fmulp', 'faddp'):
            src, dst = [s.strip() for s in args.split(',')]
            s, d = st_index(src), st_index(dst)
            if s != 0:
                raise ValueError("unsupported %s %s at %x" % (op, args, a))
            out.append('%sss %s, %s' % (op[1:-1], reg(0), reg(d)))
            free.insert(0, stack.pop(0)); free.sort()
        elif op == 'fxch':
            i = st_index(args)
            stack[0], stack[i] = stack[i], stack[0]
        elif op == 'fstps':
            out.append('movss %s, %s' % (reg(0), mem(args)))
            free.insert(0, stack.pop(0)); free.sort()
        elif op.startswith('f'):
            raise ValueError("unsupported x87 op %s at %x" % (op, a))
        elif op.startswith('j'):
            if stack:
                raise ValueError("x87 stack not empty at jump %x" % a)
            out.append('%s L_%x' % (op, int(args.split()[0], 16)))
        elif op == 'int3':
            continue
        else:
            if mode == 'x64':
                if not is_core:
                    continue   # prologue/epilogue handled by the harness
                if op in ('addl', 'leal'):
                    out.append(to64(op[:-1] + 'q ' + args))
                else:
                    out.append(op + ' ' + args)  # decl %ecx etc.
            else:
                out.append(op + ' ' + args)
    if stack:
        raise ValueError("x87 stack not empty at end of %x" % start)
    return out, max_used


def main():
    ins = parse(sys.argv[1]); mode = sys.argv[2]
    for name, s, e in FUNCS:
        code, used = translate(ins, s, e, mode)
        print('# %s (orig %#x..%#x), xmm regs used: %d' % (name, s, e, used))
        if mode == 'i386':
            print('.globl _%s\n_%s:' % (name, name))
        else:
            print('.globl _%s_core\n_%s_core:' % (name, name))
        for c in code:
            c = c.replace('L_', 'L_%s_' % name)
            print(c if c.endswith(':') else '    ' + c)
        print()


if __name__ == '__main__':
    main()
