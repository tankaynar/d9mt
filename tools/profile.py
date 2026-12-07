"""Analyse d9mt_autotest in-process samples (D9MT_AUTO_SAMPLE) against gta_sa.exe.

Usage: python3 profile.py <gta_sa.exe> <samples.bin> [top_n]
Function boundaries = call targets found by disassembling the main .text (no symbols in the exe); a sample's
function is the nearest start <= EIP. Self = EIP in the function; incl = function is EIP's or on the sampled stack.
x87 = x87 instructions in the function body, fp% = share of its instructions that are x87.
"""
import struct, sys, subprocess, re, bisect, collections, os, pickle

exe, sp = sys.argv[1], sys.argv[2]
top = int(sys.argv[3]) if len(sys.argv) > 3 else 40
TEXT_LO, TEXT_HI = 0x401000, 0x856E00

cache = sp + '.funcs.pickle'
cache = os.path.join(os.path.dirname(os.path.abspath(__file__)), '.gta_funcs.pickle')
if os.path.exists(cache):
    starts, ninstr, nx87 = pickle.load(open(cache, 'rb'))
else:
    out = subprocess.run(['i686-w64-mingw32-objdump', '-d', '--no-show-raw-insn', f'--start-address={TEXT_LO}',
                          f'--stop-address={TEXT_HI}', exe], capture_output=True, text=True).stdout
    line = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')
    ins = []
    targets = set()
    for l in out.splitlines():
        m = line.match(l)
        if not m: continue
        a, op, args = int(m.group(1), 16), m.group(2), m.group(3)
        ins.append((a, op))
        if op.startswith('call'):
            t = re.match(r'(?:0x)?([0-9a-f]+)', args)
            if t:
                t = int(t.group(1), 16)
                if TEXT_LO <= t < TEXT_HI: targets.add(t)
    # virtual functions are never call targets: add code pointers stored in .rdata/.data (vtables, jump tables are
    # filtered by requiring the address to be an instruction start that follows a ret/int3/nop/jmp padding)
    import struct as _st
    insset = {a for a, _ in ins}
    prevop = {}
    for k in range(1, len(ins)): prevop[ins[k][0]] = ins[k - 1][1]
    raw = open(exe, 'rb').read()
    pe = _st.unpack_from('<I', raw, 0x3c)[0]
    nsec = _st.unpack_from('<H', raw, pe + 6)[0]
    opt = _st.unpack_from('<H', raw, pe + 20)[0]
    for k in range(nsec):
        sh = pe + 24 + opt + 40 * k
        name = raw[sh:sh + 8].rstrip(b'\0')
        vsz, va, rsz, roff = _st.unpack_from('<IIII', raw, sh + 8)
        if name not in (b'.rdata', b'.data'): continue
        for o in range(roff, roff + rsz - 3, 4):
            v = _st.unpack_from('<I', raw, o)[0]
            if TEXT_LO <= v < TEXT_HI and v in insset and prevop.get(v, '').startswith(('ret', 'int3', 'nop', 'jmp', 'xchg')):
                targets.add(v)
    starts = sorted(targets)
    ninstr = collections.Counter(); nx87 = collections.Counter()
    for a, op in ins:
        i = bisect.bisect_right(starts, a) - 1
        if i < 0: continue
        f = starts[i]
        ninstr[f] += 1
        if op.startswith('f') and op not in ('fs', 'fwait'): nx87[f] += 1
    pickle.dump((starts, ninstr, nx87), open(cache, 'wb'))

def func(a):
    if not (TEXT_LO <= a < TEXT_HI): return None
    i = bisect.bisect_right(starts, a) - 1
    return starts[i] if i >= 0 else None

data = open(sp, 'rb').read()
N = len(data) // 68
selfc = collections.Counter(); incl = collections.Counter(); other = collections.Counter()
for k in range(N):
    eip, n, *rets = struct.unpack_from('<17I', data, k * 68)
    f = func(eip)
    if f is None:
        other['rwcseg/sse' if 0x857000 <= eip < 0x857600 else 'outside gta_sa.exe .text' if eip < 0x400000 or eip >= 0x1000000 else 'gta_sa.exe other'] += 1
    else:
        selfc[f] += 1
    seen = {f} if f else set()
    for r in rets[:n]:
        g = func(r)
        if g: seen.add(g)
    for g in seen: incl[g] += 1

print(f'{N} samples; in gta_sa.exe .text: {sum(selfc.values())} ({100*sum(selfc.values())/N:.0f}%)')
for k, v in other.most_common(): print(f'   {v:6d} {100*v/N:5.1f}%  {k}')
print(f'\nTop {top} by SELF time:')
print('  self%   incl%   func      size  x87  fp%')
for f, v in selfc.most_common(top):
    print(f'  {100*v/N:5.1f}  {100*incl[f]/N:6.1f}   {f:08x} {ninstr[f]:5d} {nx87[f]:4d} {100*nx87[f]/max(1,ninstr[f]):4.0f}')
print(f'\nTop {top} by INCLUSIVE time:')
for f, v in incl.most_common(top):
    print(f'  {100*selfc[f]/N:5.1f}  {100*v/N:6.1f}   {f:08x} {ninstr[f]:5d} {nx87[f]:4d} {100*nx87[f]/max(1,ninstr[f]):4.0f}')
tot_x87_self = sum(v for f, v in selfc.items() if nx87[f] * 5 >= ninstr[f])
print(f'\nself time in functions that are >=20% x87 instructions: {100*tot_x87_self/N:.1f}%')
