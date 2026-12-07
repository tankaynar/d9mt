"""Poor man's sampling profiler for a (Rosetta-translated) process using LLDB's API.

Usage: xcrun python3 sampler.py <pid> <wait_seconds> <sample_seconds> <out.json>

Attaches, lets the process run for <wait_seconds>, then repeatedly stops it,
records every thread's PC, and resumes it. Always detaches (never kills),
including on errors, Ctrl-C, SIGTERM or the internal watchdog.
"""
import sys, time, json, signal, threading
sys.path.insert(0, "/Applications/Xcode.app/Contents/SharedFrameworks/LLDB.framework/Resources/Python")
import lldb

pid, wait_s, sample_s, out = int(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
INTERVAL = 0.010
HARD_LIMIT = wait_s + sample_s + 120  # watchdog: always detach before this

dbg = lldb.SBDebugger.Create()
dbg.SetAsync(True)
target = dbg.CreateTarget("")
listener = dbg.GetListener()
proc = None
stop_flag = threading.Event()


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def wait_for(state, timeout=10.0):
    ev = lldb.SBEvent()
    end = time.time() + timeout
    while time.time() < end:
        if proc.GetState() == state:
            return True
        if listener.WaitForEvent(1, ev):
            if lldb.SBProcess.EventIsProcessEvent(ev) and lldb.SBProcess.GetStateFromEvent(ev) == state:
                return True
    return proc.GetState() == state


def safe_detach():
    if proc is None or not proc.IsValid():
        return
    st = proc.GetState()
    if st in (lldb.eStateExited, lldb.eStateDetached, lldb.eStateInvalid):
        return
    try:
        if st == lldb.eStateRunning:
            proc.Stop()
            wait_for(lldb.eStateStopped, 10)
        err = proc.Detach()  # detach resumes the process; never Kill()
        log("detached:", "ok" if err.Success() else err.GetCString())
    except Exception as e:
        log("detach error:", e)


def on_signal(signum, frame):
    stop_flag.set()


signal.signal(signal.SIGINT, on_signal)
signal.signal(signal.SIGTERM, on_signal)
signal.signal(signal.SIGHUP, on_signal)

watchdog = threading.Timer(HARD_LIMIT, stop_flag.set)
watchdog.daemon = True
watchdog.start()

samples = []
try:
    err = lldb.SBError()
    log("attaching to", pid)
    proc = target.AttachToProcessWithID(listener, pid, err)
    if not err.Success():
        raise SystemExit("attach failed: " + str(err.GetCString()))
    wait_for(lldb.eStateStopped, 120)
    log("attached, resuming")
    proc.Continue()
    wait_for(lldb.eStateRunning, 10)

    end_wait = time.time() + wait_s
    while time.time() < end_wait and not stop_flag.is_set():
        time.sleep(0.2)

    log("sampling for", sample_s, "s")
    end = time.time() + sample_s
    while time.time() < end and not stop_flag.is_set():
        time.sleep(INTERVAL)
        proc.Stop()
        if not wait_for(lldb.eStateStopped, 5):
            log("could not stop process; ending")
            break
        snap = []
        for th in proc:
            f = th.GetFrameAtIndex(0)
            snap.append([th.GetThreadID(), th.GetName() or "", f.GetPC(),
                         f.GetModule().GetFileSpec().GetFilename() or "",
                         f.GetFunctionName() or ""])
        samples.append([time.time(), snap])
        proc.Continue()
        if not wait_for(lldb.eStateRunning, 5):
            log("could not resume process; ending")
            break
    log("samples taken:", len(samples))
finally:
    safe_detach()
    with open(out, "w") as fh:
        json.dump(samples, fh)
    log("wrote", out)
    lldb.SBDebugger.Destroy(dbg)
