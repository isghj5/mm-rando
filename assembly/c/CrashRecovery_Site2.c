/* .site2 (0x800E8784, code segment): recovery thread, reset stub, drain
 * walk, helpers, and .site2d data. Installed by CrashRecovery.Patch.asm. */
#include "CrashRecovery.h"

/* .site2d data (writable RAM, initial values emitted into the site2 binary). */
IN_SITE2D volatile u32 gCrStatus  = STATUS_NOT_ATTEMPTED; /* 0..4 (see STATUS_*) */
IN_SITE2D volatile u32 gCrAttempt = 0;                    /* telemetry only */
IN_SITE2D volatile u32 gResetTrace = 0;
/* reset_stub stage marker: 1=entered, 2=ints off, 3=queues emptied,
 * 4=compare armed, 5=BSS cleared. Read after an A-press lockup. */
IN_SITE2D volatile u32 gEndgTrapFired = 0;
/* One-shot EnDg test-trap arming flag; ROM-loaded 0 re-arms every boot. */

/* Fresh OSThread struct for the recovery thread (0x1B0 B). Deliberately not
 * gGraphThread: osCreateThread prepends (tlnext = old head), and reusing the
 * faulted gGraphThread — still the active-queue head — made its tlnext point
 * at itself, poisoning every later queue walk, including osDestroyThread
 * inside SysFlashrom_AwaitResult. A fresh struct prepends cleanly. */
IN_SITE2D __attribute__((aligned(8))) u8 gRecoveryThread[0x1B0] = { 0 };

IN_SITE2D char gStrSaved[]   = "     Save complete!     "; /* 24 chars: centered at x=64 */
IN_SITE2D char gStrFailed[]  = "      Save failed!      ";
IN_SITE2D char gStrSkipped[] = "      Save skipped      ";
/* Vanilla celebratory lines, reproduced here rather than referenced from
 * boot-rodata. */
IN_SITE2D char gStrCongrat[]  = "    CONGRATURATIONS!    ";
IN_SITE2D char gStrThankYou[] = "       THANK YOU!       ";
IN_SITE2D char gStrDebugger[] = " You are great debugger!";

/* Helpers for the Site-1 hooks, kept here (spare Site-2 space) and noinline
 * on purpose: gcc 16.2 miscompiles direct gCrStatus stores and pad reads
 * in the hook bodies (see spawn_hook / endpage_hook). */
IN_SITE2 __attribute__((noinline)) void set_status(u32 v) {
    gCrStatus = v;
}
IN_SITE2 __attribute__((noinline)) void stop_graph_thread(void) {
    z2_osStopThread((void*)gGraphThread);
}
IN_SITE2 __attribute__((noinline)) u16 read_inputs_btn(void) {
    return inputs0_press_button;
}

/* Walk the active queue for an in-flight flashrom thread (priority 13) and
 * block until its write finishes. A second WriteDataAsync on top of a live
 * flashrom thread would corrupt the global sSysFlashromThread, so reap it
 * first. priority @ +0x04 (s32), end marker -1, tlnext @ +0x0C.
 *
 * The recovery thread is itself priority 13, so the head (ourselves) must
 * be skipped; the self-loop return below covers the sole-node case.
 *
 * Do not reshape this function: gcc 16.2's VR4300 delay-slot scheduler
 * miscompiles it when the identity check is inside the loop (double advance,
 * skipping threads) or when it is inlined into recovery_body (v0 clobber),
 * and the form only compiles correctly with -fno-reorder-blocks (Makefile
 * CFLAGS). Keep the head-only skip and the single backward branch. */
IN_SITE2 static void drain_flash_write(void) {
    u8* t = (u8*)z2_osGetActiveQueue();
    /* Head is gRecoveryThread (prepended by osCreateThread). Skip it; the
     * self-loop return is a belt-and-braces guard for the sole-node case. */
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

/* A = reset: cold restart (boot -> title -> file select -> load emergency
 * save). Never returns. Jumps straight to bootproc, inlining entrypoint's
 * work (clear boot BSS, set sp, jump) because entrypoint itself is zeroed
 * by Main_InitMemory's framebuffer_lo bzero. */
IN_SITE2 void reset_stub(void) {
    gResetTrace = 1;
    /* Interrupts stay off through the whole setup: __osRunningThread is
     * nulled below and the exception handler dereferences it, so none may
     * fire until dispatch restores the new idle thread's context. */
    (void)z2_osDisableInt();
    gResetTrace = 2;

    /* Empty both queues: osInitialize never resets them, and the BSS clear
     * below zeroes the old thread structs. Run queue links via next (+0x00),
     * active queue via tlnext (+0x0C); both heads go to the sentinel. */
    *(u32*)osActiveQueue = osThreadTail;
    *(u32*)osRunQueue    = osThreadTail;
    *(u32*)osThreadTail  = 0; /* sentinel->next: empty run queue */
    *(u32*)(osThreadTail + OSThread_TLNEXT_OFF) = osThreadTail;

    /* Null __osRunningThread so bootproc's osStartThread takes the direct
     * dispatch path instead of re-enqueueing the just-zeroed fault thread. */
    *(u32*)osRunningThread = 0;
    /* Force PI/SI access-queue re-creation: their "enabled" flags live
     * outside the boot-BSS clear and stay 1, so the getters would skip
     * re-seeding a zeroed queue and block/fault in osRecvMesg. */
    *(u32*)osPiAccessQueueEnabled = 0;
    *(u32*)osSiAccessQueueEnabled = 0;
    /* Manager "already created" flags are .data and stay 1 after a crash;
     * zeroing them lets Idle_ThreadEntry recreate the PI/VI managers. */
    *(u32*)osPiDevMgr = 0;
    *(u32*)osViDevMgr = 0;
    /* .data too; a crash could leave it 0, skipping DMA chunking. */
    *(u32*)gDmaMgrDmaBuffSize = 0x2000u;
    gResetTrace = 3;

    /* Arm a future compare (~4G cycles): Compare still holds a crash-time
     * value and osInitialize does not arm it, so a past Compare would fire
     * continuously and starve Idle_ThreadEntry. */
    z2_osSetCompare(z2_osGetCount() + 0x40000000u);
    gResetTrace = 4;

    /* Clear boot BSS (queue heads at 0x80097Exx sit below this range, so
     * the emptying above survives), then set sp to the boot-stack top
     * (0x80099AF0 + 0x400) and jump to bootproc. */
    {
        volatile u32* p = (volatile u32*)bootSegmentBssStart;
        u32 n = BOOT_BSS_SIZE / 4u;
        while (n-- != 0u) {
            *p++ = 0;
        }
    }
    gResetTrace = 5;
    /* Re-arm osCartRomInit AFTER the clear: sCartRomNeedsInit sits inside
     * the cleared range, so without this osCartRomInit early-returns on a
     * zeroed __CartRomHandle and every DMA silently fails. */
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

/* One-shot crash trigger for test ROMs only (not installed by the shipped
 * patch): EnDg_Update's first two words are replaced by `jal` here. First
 * call faults with an AdEL (load from 0); later calls re-execute the
 * original `addiu sp,sp,-64` and return. The flag is ROM-loaded, so it
 * re-arms on every cold boot. */
IN_SITE2 void endg_trap_stub(void) {
    if (gEndgTrapFired == 0) {
        gEndgTrapFired = 1;
        *(volatile u32*)0u; /* AdEL: address 0 */
    }
    __asm__ volatile("addiu $sp, $sp, -64" ::: "memory");
}

/* Recovery thread entry (runs on the graph stack). Builds the save with
 * func_80145698 (no cycle mutation) and writes the main slot only, leaving
 * the backup slot as write-failure insurance. Must never return. */
IN_SITE2 void recovery_body(void) {
    u32 fakeCtx[SramContext_SIZE / 4]; /* fake SramContext on this (graph) stack */
    u8* saveBuf;
    s32 fileNum;

    /* Guards: any failure -> SKIPPED. */
    if (z2_SysFlashrom_IsInit() == 0)          goto skip;   /* no flash */
    if (flashSaveAvailable == 0)            goto skip;   /* not during play */
    fileNum = saveFileNum;
    if (fileNum == (s32)0xFF)               goto skip;   /* file select / no file */
    if (fileNum < 0 || fileNum > 2)         goto skip;   /* garbage: fileNum*2 would index
                                                            gFlashSaveStartPages OOB */
    saveBuf = play_saveBuf;
    if (saveBuf == 0)                       goto skip;   /* crash before play-state init */

    /* Drain an in-flight flash write first (separate function on purpose:
     * see drain_flash_write). */
    drain_flash_write();

    /* Build the save buffer: func_80145698 reads only sramCtx->saveBuf,
     * copies gSaveContext into it and checksums it. */
    for (u32 i = 0; i < SramContext_SIZE / 4; i++) fakeCtx[i] = 0;
    fakeCtx[OFF_SramContext_saveBuf / 4] = (u32)saveBuf; /* saveBuf @ +0x04 */
    z2_sram_build(fakeCtx);

    /* Write the main slot only. WriteDataAsync + AwaitResult, not WriteSync
     * (void; drops the self-verify result). AwaitResult returns 0 on success. */
    gCrAttempt++;
    z2_SysFlashrom_WriteDataAsync(saveBuf,
                               (u32)((s32*)gFlashSaveStartPages)[fileNum * 2],
                               (u32)((s32*)gFlashSaveNumPages)[fileNum * 2]);
    gCrStatus = (z2_SysFlashrom_AwaitResult() == 0) ? STATUS_SAVED : STATUS_FAILED;
    goto done;

skip:
    gCrStatus = STATUS_SKIPPED;
done:
    /* Recovery thread must never return — yield forever. */
    for (;;) { z2_Fault_Sleep(1000); }
}
