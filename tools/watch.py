"""Attach to a (Rosetta) process, watch a memory location for writes, and report
who writes a given 16-bit value there. Always detaches (never kills).

Usage: xcrun python3 watch.py <pid> <hex addr> <hex value16> <timeout_s> <out.txt>
"""
import sys, time, struct, threading, signal
sys.path.insert(0, "/Applications/Xcode.app/Contents/SharedFrameworks/LLDB.framework/Resources/Python")
import lldb

pid, addr, want, timeout, out = int(sys.argv[1]), int(sys.argv[2], 16), int(sys.argv[3], 16), float(sys.argv[4]), sys.argv[5]
dbg = lldb.SBDebugger.Create(); dbg.SetAsync(True)
# let Wine handle its own faults (it uses signals); otherwise lldb stops on every one
dbg.HandleCommand("settings set platform.plugin.darwin.ignored-exceptions EXC_BAD_ACCESS|EXC_BAD_INSTRUCTION|EXC_ARITHMETIC")
target = dbg.CreateTarget(""); listener = dbg.GetListener()
proc = None; lines = []
def log(*a):
    s = " ".join(str(x) for x in a); print(time.strftime("%H:%M:%S"), s, flush=True); lines.append(s)

def wait_for(states, t=10.0):
    ev = lldb.SBEvent(); end = time.time() + t
    while time.time() < end:
        if proc.GetState() in states: return proc.GetState()
        listener.WaitForEvent(1, ev)
    return proc.GetState()

def read16():
    err = lldb.SBError(); b = proc.ReadMemory(addr, 2, err)
    return struct.unpack("<H", b)[0] if err.Success() else None

def dump_thread(th):
    fr = th.GetFrameAtIndex(0)
    log("thread", th.GetThreadID(), th.GetName(), "pc=%#x" % fr.GetPC(), fr.GetModule().GetFileSpec().GetFilename(), fr.GetFunctionName())
    regs = {}
    for rs in fr.GetRegisters():
        for r in rs:
            if r.GetName() in ("rax","rbx","rcx","rdx","rsi","rdi","rbp","rsp","rip","eax","ebx","ecx","edx","esi","edi","ebp","esp","eip"):
                regs[r.GetName()] = r.GetValueAsUnsigned()
    log("regs", " ".join("%s=%#x" % kv for kv in sorted(regs.items())))
    sp = regs.get("rsp", regs.get("esp", 0)) & 0xffffffffffffffff
    err = lldb.SBError()
    for base in (sp, sp & 0xffffffff):
        b = proc.ReadMemory(base, 256, err)
        if err.Success():
            words = struct.unpack("<64I", b)
            log("stack@%#x" % base, " ".join("%08x" % w for w in words))
    for i in range(min(th.GetNumFrames(), 12)):
        f = th.GetFrameAtIndex(i)
        log("  frame", i, "%#x" % f.GetPC(), f.GetModule().GetFileSpec().GetFilename(), f.GetFunctionName())

try:
    err = lldb.SBError()
    log("attaching", pid)
    proc = target.AttachToProcessWithID(listener, pid, err)
    if not err.Success(): raise SystemExit("attach failed: %s" % err.GetCString())
    wait_for([lldb.eStateStopped], 120)
    log("attached; current value at %#x = %s" % (addr, hex(read16() or 0)))
    werr = lldb.SBError()
    wp = target.WatchAddress(addr, 2, False, True, werr)
    if not werr.Success():
        log("watchpoint failed:", werr.GetCString())
        raise SystemExit
    log("watchpoint set")
    end = time.time() + timeout; hits = 0
    while time.time() < end:
        proc.Continue()
        if wait_for([lldb.eStateRunning, lldb.eStateExited, lldb.eStateDetached], 10) != lldb.eStateRunning:
            log("could not resume; state", proc.GetState()); break
        st = wait_for([lldb.eStateStopped, lldb.eStateExited, lldb.eStateDetached], max(1, end - time.time()))
        if st != lldb.eStateStopped:
            log("state", st); break
        v = read16(); hits += 1
        stopped = [t for t in proc if t.GetStopReason() == lldb.eStopReasonWatchpoint]
        if not stopped:
            reasons = set(t.GetStopReason() for t in proc)
            if hits < 5 or hits % 100 == 0: log("stop without watchpoint #%d, reasons" % hits, reasons, "value %#x" % (v or 0))
            if lldb.eStopReasonException in reasons or lldb.eStopReasonSignal in reasons:
                if hits < 3:
                    for th in [t for t in proc if t.GetStopReason() in (lldb.eStopReasonException, lldb.eStopReasonSignal)][:1]:
                        log("exception/signal stop:"); dump_thread(th)
            if hits > 2000: log("too many non-watchpoint stops; giving up"); break
        if stopped and hits < 50:
            th = stopped[0]; f = th.GetFrameAtIndex(0)
            log("write #%d value now %#x by" % (hits, v or 0), "pc=%#x" % f.GetPC(), f.GetModule().GetFileSpec().GetFilename(), f.GetFunctionName())
        if v == want:
            log("BAD VALUE %#x written (hit %d)" % (v, hits))
            for th in (stopped or [t for t in proc][:1]): dump_thread(th)
            break
    else:
        log("timeout; hits:", hits)
finally:
    if proc and proc.IsValid() and proc.GetState() not in (lldb.eStateExited, lldb.eStateDetached):
        if proc.GetState() == lldb.eStateRunning:
            proc.Stop(); wait_for([lldb.eStateStopped], 10)
        for w in range(target.GetNumWatchpoints()):
            target.DeleteWatchpoint(target.GetWatchpointAtIndex(w).GetID())
        e = proc.Detach(); log("detached:", "ok" if e.Success() else e.GetCString())
    open(out, "w").write("\n".join(lines) + "\n")
