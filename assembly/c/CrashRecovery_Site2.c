/* ============================================================================
 * CrashRecovery_Site2.c — .site2 (0x800E8784, 1820 B, code segment, RAM):
 * drain_flash_write, recovery_body, reset_stub, endg_trap_stub, helpers,
 * and .site2d status words / strings / gRecoveryThread.
 * Ported from crash-recovery/crash_recovery.c; ADDR_* casts replaced by
 * direct z2_* calls (externs in z64addresses.h) and data macros.
 * ========================================================================= */
#include "CrashRecovery.h"

/* ==========================================================================
 * OUR DATA — .site2d (Site-2 run, writable RAM). Initial values are emitted
 * into the site2 binary.
 * ========================================================================= */
IN_SITE2D volatile u32 gCrStatus  = STATUS_NOT_ATTEMPTED; /* 0..4 (see STATUS_*) */
IN_SITE2D volatile u32 gCrAttempt = 0;                    /* telemetry: recovery attempts */
/* reset_stub stage marker (diagnostic): 1=entered, 2=ints off, 3=queues
 * emptied + runningThread nulled, 4=compare armed, 5=boot BSS cleared, about to jump to bootproc.
 * Read after an A-press lockup to see how far reset_stub got. */
IN_SITE2D volatile u32 gResetTrace = 0;
/* One-shot EnDg trap arming flag (test ROM only, see endg_trap_stub).
 * ROM-loaded initial 0 -> re-arms on every cold boot. */
IN_SITE2D volatile u32 gEndgTrapFired = 0;

/* Fresh OSThread struct for the recovery thread (size 0x1B0, PR/os_thread.h).
 * Deliberately NOT gGraphThread: osCreateThread() prepends by setting
 * thread->tlnext = __osActiveQueue; __osActiveQueue = thread. Reusing the
 * faulted gGraphThread — which was still the active-queue head — made
 * gGraphThread->tlnext = itself (self-loop). That poisoned every later queue
 * walk: the drain (fixed in §0.2) and, fatally, osDestroyThread() inside
 * SysFlashrom_AwaitResult, whose walk from the head never finds the -1
 * sentinel or the flashrom thread and spins forever (CPULOG, 2026-12-21).
 * A fresh struct prepends cleanly: tlnext = old head, chain intact. */
IN_SITE2D __attribute__((aligned(8))) u8 gRecoveryThread[0x1B0] = { 0 };

IN_SITE2D char gStrSaved[]   = "     Save complete!     "; /* 24 chars: centered at x=64 */
IN_SITE2D char gStrFailed[]  = "      Save failed!      ";
IN_SITE2D char gStrSkipped[] = "      Save skipped      ";
/* Keep the vanilla celebratory lines (owner Q6: only status line + fill change),
 * reproduced here so we do not depend on boot-rodata string addresses. */
IN_SITE2D char gStrCongrat[]  = "    CONGRATURATIONS!    ";
IN_SITE2D char gStrThankYou[] = "       THANK YOU!       ";
IN_SITE2D char gStrDebugger[] = " You are great debugger!";

/* ==========================================================================
 * Helpers for Site-1 hooks, kept here (plenty of spare Site-2 run) and
 * noinline on purpose: see spawn_hook / endpage_hook comments — gcc 16.2
 * miscompiles direct gCrStatus stores and pad reads in the hook bodies.
 * Non-static: called cross-site from .site1 (declared in CrashRecovery.h).
 * ========================================================================= */
IN_SITE2 __attribute__((noinline)) void set_status(u32 v) {
    gCrStatus = v;
}
IN_SITE2 __attribute__((noinline)) void stop_graph_thread(void) {
    z2_osStopThread((void*)gGraphThread);
}
IN_SITE2 __attribute__((noinline)) u16 read_inputs_btn(void) {
    return inputs0_press_button;
}

/*
 * drain_flash_write — walk the active thread queue for an in-flight flashrom
 * thread and, if present, block until its write finishes (reap it).
 *
 * DESIGN (plan §3.3.1 / §6.3): if the crash landed mid-write, a flashrom
 * thread (priority 13) may still be running; a second WriteDataAsync would
 * osCreateThread on top of the global sSysFlashromThread -> corruption. Walk
 * the active queue (same walk as Fault_FindFaultedThread) and reap it first.
 * priority is s32 @ +0x04, end marker == -1, tlnext @ +0x0C.
 *
 * SKIP OURSELVES (rewritten 2026-12-20 after in-emulator GDB diagnosis): this
 * thread is ALSO priority Z_PRIORITY_FLASHROM (13), so the walk must NEVER
 * match it -- if it does, it calls SysFlashrom_AwaitResult, which
 * osRecvMesg(BLOCK)s forever when no write is in flight (the common case) ->
 * recovery deadlocks -> the endpage hook times out -> false "Save failed!".
 *
 * The head-only skip (below) is necessary but was NOT sufficient when the
 * recovery thread reused the faulted graph thread's OSThread (gGraphThread):
 * osCreateThread links a thread with `tlnext = __osActiveQueue;
 * __osActiveQueue = thread` (createthread.c:25-26), and the faulted graph
 * thread was STILL the active-queue head when spawn_hook ran osCreateThread,
 * so gGraphThread->tlnext = gGraphThread -- a SELF-LOOP. The head-only skip
 * (t = head->tlnext) is then a no-op, the walk reads our own priority 13,
 * matches, and deadlocks -- in exactly the scenario the drain exists for
 * (game frozen, recovery thread the only runnable node). Verified via GDB on
 * the emulator 2026-12-20: active queue = one self-referencing node,
 * gCrStatus stuck SAVING, gCrAttempt 0, "Save failed!" after the ~3 s
 * endpage timeout. The self-loop ALSO poisoned osDestroyThread() inside
 * SysFlashrom_AwaitResult (its queue walk never finds the -1 sentinel) --
 * CPULOG 2026-12-21, Run 4 freeze.
 *
 * Fix (two layers): (1) spawn_hook now uses a FRESH OSThread struct
 * (gRecoveryThread), which prepends cleanly -- tlnext = old head, chain
 * intact; the self-loop cannot occur. (2) After the head-only skip, if t is
 * STILL gRecoveryThread (self-loop: we are the sole node), nothing else is
 * in the queue to reap -- return (belt-and-braces). The mid-write
 * crash case is unaffected: there the flashrom thread was created most recently
 * (so it is the head) and the recovery thread's tlnext points at it; the
 * walk finds and reaps it exactly as before.
 *
 * CODEGEN CONSTRAINTS (2026-12-18, verified by disasm + instruction simulator):
 * 1. This MUST be its own function, not inlined into recovery_body. With the
 *    walk inside recovery_body, gcc 16.2's VR4300 delay-slot scheduler hoists
 *    the post-walk fakeCtx setup (addiu v0,sp,16) into the walk's -1-check
 *    delay slot -- clobbering the thread pointer v0 on the fallthrough, so the
 *    walk's next load reads sp+28 (stack garbage) and chases it (may fault the
 *    recovery thread -> false "Save failed!"). -fno-reorder-blocks does NOT
 *    stop this (it is delay-slot scheduling, not block reordering).
 * 2. The identity check MUST stay OUT of the loop (head-only, below). With it
 *    inside (while + compound if), the scheduler emits two branches whose
 *    delay slots BOTH advance the thread pointer -- the continue path advances
 *    TWICE per iteration (skips every other thread; a mid-write flashrom
 *    thread can be missed -> the corruption this guard exists to prevent).
 *    The head-only form compiles to one backward branch whose continue-delay
 *    slot is the only advance.
 * 3. The production flag set (build.sh) is REQUIRED for this extracted form.
 *    Without -fno-reorder-blocks (all other flags present), the scheduler
 *    hoists the AwaitResult lui into the prio-check branch's delay slot: v0 is
 *    clobbered on both outcomes and the == check degrades to beql (<=) --
 *    AwaitResult would be called on any lower-priority thread -> osRecvMesg
 *    (BLOCK) deadlock. Verified by per-flag compile: only -fno-reorder-blocks
 *    changes the layout. (Item 1's clobber is the INLINED variant of the same
 *    scheduler behavior; extraction + this flag together are what fix it.)
 * 4. Residual (documented, accepted): the self-loop orphans any nodes that
 *    followed the faulted thread (ULK queues are sentinel-terminated, and the
 *    game is frozen in fault, so in practice the recovery thread is the only
 *    node); a mid-write flashrom thread is never orphaned because it is the
 *    head in that case. Worst case for any straggler = a missed drain, degraded
 *    to a red status screen, never corruption.
 */
IN_SITE2 static void drain_flash_write(void) {
    u8* t = (u8*)z2_osGetActiveQueue();
    /* Head is gRecoveryThread (fresh struct, prepended by osCreateThread).
     * Skip it: it is prio 13 like the flashrom thread we hunt. The
     * self-loop return below can no longer trigger at spawn (fresh struct
     * prepends cleanly), but keep it as a belt-and-braces guard. */
    if (t == (u8*)gRecoveryThread) {
        t = *(u8**)(t + OSThread_TLNEXT_OFF); /* head = us: skip */
        if (t == (u8*)gRecoveryThread) return; /* self-loop: sole node, nothing to reap */
    }
    for (;;) {
        s32 prio = *(s32*)(t + OSThread_PRIORITY_OFF);
        if (prio == -1) break; /* end of queue */
        if (prio == Z_PRIORITY_FLASHROM) { /* flashrom thread in flight */
            z2_SysFlashrom_AwaitResult(); /* block until the write finishes + reap */
            break;
        }
        t = *(u8**)(t + OSThread_TLNEXT_OFF);
    }
}

/*
 * reset_stub — A = reset. Cold restart (boot -> title -> file select ->
 * load emergency save). Never returns. Lives in .site2 (-O1 size);
 * endpage_hook reaches it via an absolute cross-segment jal.
 *
 * Does NOT jump to entrypoint (0x80080000): Main_InitMemory's
 * bzero(framebuffer_lo) ends at 0x80080060 and zeroes entrypoint's 0x34
 * bytes, leaving only a NOP sled into bootproc (Run 10 finding). Instead
 * it inlines entrypoint's work (entry.s): clear boot BSS, set sp to the
 * boot stack top, then jump straight to bootproc (0x80080060).
 */
IN_SITE2 void reset_stub(void) {
    gResetTrace = 1;
    /* Clean-slate the OS state BEFORE entrypoint. Interrupts stay OFF
     * across the whole setup (no restore): __osRunningThread is nulled
     * below and the exception handler dereferences it unconditionally,
     * so no interrupt may fire until dispatch restores the new idle
     * thread's context (whose SR has IE set). */
    (void)z2_osDisableInt();
    gResetTrace = 2;

    /* Empty both queues. osInitialize never resets __osActiveQueue/
     * __osRunQueue, while entrypoint's BSS clear zeroes the old thread
     * structs; dispatching any pre-reset thread then restores a zeroed
     * context (Run 7 PC=0 bus-error loop). The run queue links via
     * `next` (+0x00) and terminates at the sentinel (prio -1); the
     * active queue links via `tlnext` (+0x0C) and is circular through
     * the sentinel, so both heads go to the sentinel and the sentinel's
     * tlnext points at itself. */
    *(u32*)osActiveQueue = osThreadTail;
    *(u32*)osRunQueue    = osThreadTail;
    *(u32*)osThreadTail  = 0; /* sentinel->next: empty run queue */
    *(u32*)(osThreadTail + OSThread_TLNEXT_OFF) = osThreadTail;

    /* Null __osRunningThread: bootproc's osStartThread(&sIdleThread)
     * then takes the `__osDispatchThread()` direct path instead of
     * re-enqueueing the just-zeroed fault thread via __osEnqueueAndYield. */
    *(u32*)osRunningThread = 0;
    /* Force PI access queue re-creation: __osPiAccessQueueEnabled lives in
     * libultra BSS, outside the boot-BSS clear below, so it stays 1 and
     * __osPiGetAccess() blocks in osRecvMesg(OS_MESG_BLOCK) waiting for a
     * token held by a dead thread (Run 11: osCartRomInit never returned).
     * Clearing it makes the first __osPiGetAccess() re-seed the queue. */
    *(u32*)osPiAccessQueueEnabled = 0;
    /* Same for the SI access queue (Run 13): __osSiAccessQueue (0x8009CEB8)
     * sits INSIDE the boot-BSS clear below, so the clear zeroes it while
     * __osSiAccessQueueEnabled (0x80097E30, libultra .data) stays 1.
     * __osSiGetAccess() then skips re-creation and osSendMesg/osRecvMesg
     * on a zeroed queue faults in __osEnqueueThread (queue head NULL,
     * badvaddr 4) — main thread died in PadSetup_Init -> osContStartQuery
     * -> __osSiGetAccess, fault thread faulted too, idle parked. */
    *(u32*)osSiAccessQueueEnabled = 0;
    /* Manager "already created" flags (boot_sequence.md §6): __osPiDevMgr
     * and __osViDevMgr live in .data, below the boot-BSS clear, and stay 1
     * after a crash. osCreatePiManager/osCreateViManager early-return on
     * them, so on reset no PI/VI manager thread is created: DMA never
     * completes, Main_Init never reaches its code-BSS clear, and every
     * thread parks in osRecvMesg (Run 14 deadlock). Zeroing word 0 (the
     * active flag) makes Idle_ThreadEntry recreate both managers. */
    *(u32*)osPiDevMgr = 0;
    *(u32*)osViDevMgr = 0;
    /* Safety: gDmaMgrDmaBuffSize is .data too; a crash could leave it 0,
     * which skips DmaMgr_DmaRomToRam's chunk loop (z_std_dma.c:63).
     * Restore the default (DMAMGR_DEFAULT_BUFSIZE). */
    *(u32*)gDmaMgrDmaBuffSize = 0x2000u;
    gResetTrace = 3;

    /* Arm a FUTURE compare. The IPL normally leaves Compare sane, but we
     * jump straight to entrypoint, so Compare still holds a crash-time
     * (long-past) value. The counter interrupt then fires continuously
     * and starves Idle_ThreadEntry before video init / timer-thread
     * creation (black screen, audio stopped, Run 8 CPULOG: handler +
     * dispatch only, idle running ~2 instructions between interrupts).
     * osInitialize does NOT arm Compare (its __osSetWatchLo writes the
     * Watch Lo register). Arm ~4G cycles (~42 s) — far past video init —
     * after which the timer thread owns Compare. */
    z2_osSetCompare(z2_osGetCount() + 0x40000000u);
    gResetTrace = 4;

    /* Inline entrypoint (entry.s), since entrypoint itself was zeroed by
     * Main_InitMemory's framebuffer_lo bzero (see header comment). Clear
     * boot BSS 0x80099500..0x8009F8B0 (0x63B0 B). The ready-queue heads
     * (0x80097Exx) sit below this range, so the emptying above survives.
     * Then set sp to sBootStack top (0x80099AF0 + 0x400) and jump to
     * bootproc (0x80080060). bootproc never returns, so the trailing
     * for(;;) is only a safety net if the jump ever returns. */
    {
        volatile u32* p = (volatile u32*)bootSegmentBssStart;
        u32 n = BOOT_BSS_SIZE / 4u;
        while (n-- != 0u) {
            *p++ = 0;
        }
    }
    gResetTrace = 5;
    /* Re-arm osCartRomInit: sCartRomNeedsInit (0x800980D0) sits INSIDE the
     * boot-BSS clear above, so the clear zeroes it. osCartRomInit then
     * early-returns without re-initializing __CartRomHandle (0x8009E610,
     * also cleared), leaving gCartHandle pointing at a zeroed handle and
     * every osEPiStartDma DMA failing silently (DmaMgr_ProcessRequest
     * ignores the error and reports completion) — overlay loads stay
     * zeroed and the graph thread faults on them. Set it AFTER the clear. */
    *(u32*)sCartRomNeedsInit = 1;
    /* sp = sBootStack (0x80099AF0) + BOOT_STACK_SIZE (0x400) = 0x80099DF0. */
    __asm__ volatile (
        "lui $29, 0x8009\n\t"
        "ori $29, $29, 0x9DF0\n\t"
        :
        :
        : "memory");
    ((void (*)(void))BOOTPROC_ENTRY)();
    for (;;) {}
}

/*
 * endg_trap_stub — one-shot crash trigger for the trap test ROM (see
 * patch_vanilla_cr.py). EnDg_Update's first two words are replaced by
 * `jal endg_trap_stub; nop`. First call after boot: sets gEndgTrapFired
 * and faults with an AdEL (load from address 0) on the graph thread.
 * Later calls: re-executes EnDg_Update's original first instruction
 * (`addiu sp,sp,-64`) and returns, so EnDg runs normally after the
 * one-shot fires. The flag lives in .site2d (ROM-loaded), so it re-arms
 * on every cold boot; A = reset therefore yields a clean second run.
 * Only t0 is touched, before EnDg_Update has used any register.
 */
IN_SITE2 void endg_trap_stub(void) {
    if (gEndgTrapFired == 0) {
        gEndgTrapFired = 1;
        *(volatile u32*)0u; /* AdEL: address 0 */
    }
    __asm__ volatile("addiu $sp, $sp, -64" ::: "memory");
}

/*
 * recovery_body — the recovery thread entry (runs on sGraphStack). Mirrors the
 * canonical save build (func_80145698) minus cycle mutation, then writes the
 * main "New Cycle" slot only (backup slot left as write-failure insurance).
 * Must NEVER return (it is an osCreateThread'd thread) — ends in a sleep loop.
 */
IN_SITE2 void recovery_body(void) {
    u32 fakeCtx[SramContext_SIZE / 4]; /* fake SramContext on this (graph) stack */
    u8* saveBuf;
    s32 fileNum;

    /* ---- guards: any failure -> SKIPPED (plan §3.3.1) ---- */
    if (z2_SysFlashrom_IsInit() == 0)          goto skip;   /* no flash */
    if (flashSaveAvailable == 0)            goto skip;   /* not during play */
    fileNum = saveFileNum;
    if (fileNum == (s32)0xFF)               goto skip;   /* file select / no file */
    if (fileNum < 0 || fileNum > 2)         goto skip;   /* garbage/0xFEDC: fileNum*2
                                                            would index gFlashSaveStartPages
                                                            OOB and write to a wrong page */
    saveBuf = play_saveBuf;
    if (saveBuf == 0)                       goto skip;   /* crash before play-state init */

    /* ---- drain an in-flight flash write (plan §3.3.1 / §6.3) ----
     * Separate function on purpose — see drain_flash_write's CODEGEN
     * CONSTRAINTS (gcc 16.2 VR4300 delay-slot scheduler corrupts the walk
     * when it shares recovery_body's delay slots). */
    drain_flash_write();

    /* ---- build the save buffer (no cycle mutation) ----
     * func_80145698 reads only sramCtx->saveBuf: it copies gSaveContext into the
     * buffer and computes the checksum. Zero the fake context, set saveBuf. */
    for (u32 i = 0; i < SramContext_SIZE / 4; i++) fakeCtx[i] = 0;
    fakeCtx[OFF_SramContext_saveBuf / 4] = (u32)saveBuf; /* saveBuf @ +0x04 */
    z2_sram_build(fakeCtx);

    /* ---- write the main slot only (backup left intact as insurance) ----
     * Use WriteDataAsync + AwaitResult (NOT WriteSync — it is void and drops the
     * self-verify result). AwaitResult returns 0 on success. */
    gCrAttempt++;
    z2_SysFlashrom_WriteDataAsync(saveBuf,
                               (u32)((s32*)gFlashSaveStartPages)[fileNum * 2],
                               (u32)((s32*)gFlashSaveNumPages)[fileNum * 2]);
    gCrStatus = (z2_SysFlashrom_AwaitResult() == 0) ? STATUS_SAVED : STATUS_FAILED;
    goto done;

skip:
    gCrStatus = STATUS_SKIPPED;
done:
    /* Recovery thread must never return — yield forever (plan §3.2). */
    for (;;) { z2_Fault_Sleep(1000); }
}
