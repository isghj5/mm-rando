/* ============================================================================
 * CrashRecovery_Site1.c — .site1 (0x8008633C, 588 B, boot, always resident).
 * Ported from crash-recovery/crash_recovery.c; ADDR_* casts replaced by
 * direct z2_* calls (externs in z64addresses.h) and data macros.
 * ========================================================================= */
#include "CrashRecovery.h"

/*
 * spawn_hook — injected at fault start, right after Fault_ThreadEntry stores
 * `sFaultInstance->faultedThread = faultedThread` (disasm @0x800839B8; hook
 * site ~0x800839BC). Runs on the fault thread. Spawns the recovery thread on
 * the dead graph stack, but ONLY after stopping the graph thread. Sets the
 * status word so the end page knows what happened.
 */
IN_SITE1 void spawn_hook(void) {
    /* Lock the graph thread first (graph_lock_research.md): the exception
     * handler stops only the faulted thread, so on an audio fault the live
     * graph thread keeps drawing over the crash screen. osStopThread is a
     * no-op when the graph thread is already STOPPED (faulted), and a
     * correct dequeue+stop when it is live. Must precede osCreateThread
     * if the gate below is ever relaxed (sGraphStack reuse). */
    stop_graph_thread();
    /* Status via the noinline helper in .site2, NOT a direct store here:
     * gcc 16.2 shared one `sw` between the two status paths in every
     * source shape tried, leaving the skip path's base register holding
     * gGraphThread's address (SKIPPED landed at 0x801F0FB4, not
     * 0x800E89AC). One store site inside the helper: no sharing possible. */
    /* Gate relaxed 2026-12-24 (V4): stop_graph_thread() above stops the
     * graph thread on every fault, so sGraphStack is quiescent even when
     * the audio thread faulted. Spawn recovery unconditionally. */
    set_status(STATUS_SAVING);
    /* osCreateThread(&gRecoveryThread, id, recovery_body, NULL, sp, prio) —
     * fresh OSThread struct (see gRecoveryThread definition), NOT
     * gGraphThread: reusing the faulted thread made its tlnext point at
     * itself, poisoning every later active-queue walk (drain + the
     * osDestroyThread inside SysFlashrom_AwaitResult — CPULOG 2026-12-21).
     * Stack is the stopped graph thread's sGraphStack. */
    z2_osCreateThread((void*)gRecoveryThread, Z_THREAD_ID_GRAPH,
                      (void*)recovery_body, (void*)0,
                      (void*)sGraphStack_top, (u8)RECOVERY_PRIORITY);
    z2_osStartThread((void*)gRecoveryThread);
}

/*
 * endpage_hook — injected at the end page's Fault_WaitForInput call: replace
 * `jal Fault_WaitForInput; nop` at 0x80083B08 with `jal endpage_hook; nop`. The
 * vanilla end-page draw just before it (Fault_FillScreenRed + 4 DrawText @
 * 0x80083AB4-0x80083B04) still runs, but this hook's FillScreen fully covers it
 * within the same frame (a few wasted DrawText calls; no visual effect). Waits
 * (capped) for a terminal recovery status, draws the status screen, then waits
 * for A (reset) or B (back to first page).
 *
 * B = back is a plain `return`: the hook's `jal` set ra = 0x80083B10 (the
 * instruction after it) = the page loop's back-edge (`while(!exit)` check), so
 * returning re-enters the loop exactly like the vanilla WaitForInput did. The
 * compiler epilogue restores s0-s7 per ABI, so the loop's callee-saved state
 * (s0 = faultedThread, s1 = instance) is intact — no mid-function jump, no
 * register contract to verify. (An earlier draft jumped to LOOP_TOP here;
 * `return` is strictly safer.)
 */
IN_SITE1 void endpage_hook(void) {
    u32 waited = 0;

    /* Wait for a terminal status (cap ~3 s @ 16 ms/tick). Timeout -> FAILED,
     * so a dead/late recovery thread can never hang the end page (plan §6.4). */
    while (gCrStatus == STATUS_SAVING) {
        if (++waited >= 180u) { gCrStatus = STATUS_FAILED; break; }
        z2_Fault_Sleep(16);
    }

    /* Draw the status screen: fill color + text (owner Q6: text + color). */
    z2_FaultDrawer_SetForeColor(COLOR_WHITE);
    z2_FaultDrawer_SetBackColor(gCrStatus == STATUS_SAVED ? COLOR_GREEN : COLOR_RED);
    z2_FaultDrawer_FillScreen();
    z2_FaultDrawer_SetBackColor(COLOR_BLACK);

    z2_FaultDrawer_DrawText(64, 80,  gStrCongrat);
    z2_FaultDrawer_DrawText(64, 90,  gCrStatus == STATUS_SAVED ? gStrSaved :
                                (gCrStatus == STATUS_SKIPPED ? gStrSkipped : gStrFailed));
    z2_FaultDrawer_DrawText(64, 100, gStrThankYou);
    z2_FaultDrawer_DrawText(64, 110, gStrDebugger);

    /* Poll A / B (autoscroll left off — owner Q8: player advances as needed).
     * Pad read via the noinline helper in .site2, tested on the snapshot.
     * (Direct reads in either source shape compiled to the same defect:
     * gcc 16.2 compiled the A test as a signed load + sign check and reused
     * v0 for the B test, but the unsigned load only ran on the A path, so
     * on the common no-A path the B test read whatever
     * Fault_UpdatePadImpl left in v0 and B never worked.) */
    for (;;) {
        z2_Fault_Sleep(16);
        z2_Fault_UpdatePadImpl();
        {
            u16 btn = read_inputs_btn();
            if (btn & BTN_A) {
                reset_stub();          /* A -> boot jump (never returns) */
            }
            if (btn & BTN_B) {
                return;          /* B -> back-edge (0x80083B10) re-enters the page loop */
            }
        }
    }
}
