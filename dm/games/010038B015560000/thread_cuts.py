# FINAL FANTASY TACTICS - The Ivalice Chronicles (010038B015560000): the replay scenario of the threading cut of this profile's main (patches.py CUTS),
# run by dm/tools/check_thread_cuts.py (rt: that module). The SDK event calls are replaced with a FIFO auto-clear event; each order of waiters and each
# job is run to see whether the job's worker is woken. The original fails (a wake is lost), the registered cut passes. Not shipped code: a development check.
GAME = '010038B015560000'


def fft(rt, path, patched):
    r = rt.Replay(path, GAME, patched)
    vm = r.vm
    wrapper, event = rt.STATE, rt.STATE + 0x100
    r.put(wrapper, event)
    waiters, ready = [], []
    signals = 0

    def sdk(uc, pc, size, data):
        nonlocal signals
        if uc.reg_read(rt.UC_ARM64_REG_X0) != event:
            raise AssertionError('event wrapper passed the wrong event pointer')
        if pc == rt.BASE + signal:
            signals += 1
            if waiters:
                ready.append(waiters.pop(0))
        uc.reg_write(rt.UC_ARM64_REG_PC, uc.reg_read(rt.UC_ARM64_REG_LR))

    # SignalEvent from the wrapper's own unpatched b at main+0x1253c (1.4.0: main+0x651630, 1.5.0: main+0x655b90); the wait is the function after it
    w = int.from_bytes(vm.mem_read(rt.BASE + 0x1253c, 4), 'little')
    imm = w & 0x3ffffff
    signal = 0x1253c + 4 * (imm - (1 << 26) if imm & 0x2000000 else imm)
    for off in (signal, signal + 0x10):
        vm.hook_add(rt.UC_HOOK_CODE, sdk, begin=rt.BASE + off, end=rt.BASE + off)
    results = []
    for order in ([0], [0, 1], [1, 0]):
        for target in order:
            waiters[:] = order
            ready.clear()
            signals = 0
            r.put(wrapper + 8, 0)
            r.call(0x12554, wrapper)
            done = False
            while ready:
                worker = ready.pop(0)
                r.call(0x12500, wrapper)
                if worker == target:
                    done = True
                else:
                    waiters.append(worker)
                if signals > 4:
                    raise AssertionError('wake relay did not quiesce')
            print(f'FFT {"patched" if patched else "original"}: waiters={order}, job={target}, done={done}, signals={signals}')
            results.append(done)
    return all(results)


def check(rt, path, original):
    """original: the original program is safe (fails on the bug); else the original fails and the registered cut passes"""
    unpatched = fft(rt, path, False)
    if original:
        return unpatched
    patched = fft(rt, path, True)   # run whatever the original gave, as every run is printed
    return not unpatched and patched
