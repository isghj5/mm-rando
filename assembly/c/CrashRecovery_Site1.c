/* .site1 (0x8008633C, boot segment, always resident): the fault-start and end-page hooks.
 * Installed by CrashRecovery.Patch.asm.
 */
#include "CrashRecovery.h"

// Fault-start hook, patched in after Fault_ThreadEntry stores faultedThread(0x800839B8). 
// Runs on the fault thread: stop the graph thread, then spawn recovery on its own stack.
IN_SITE1 void spawn_hook(void) {
    // The exception handler stops only the faulted thread, 
    //   During an audio crash, the live graph thread would keep drawing over the crash screen. 
    // osStopThread is a no-op if it already faulted.
    stop_graph_thread();
    /* Via the noinline helper in .site2: a direct store here miscompiles
     * under gcc 16.2 (one shared sw for both status paths). */
    set_status(STATUS_SAVING);
    /* Fresh OSThread struct, not gGraphThread (see its definition): reusing
     * the faulted thread made its tlnext point at itself, poisoning every
     * later queue walk. Stack is the stopped graph thread's sGraphStack. */
    z2_osCreateThread((void*)gRecoveryThread, Z_THREAD_ID_GRAPH,
                      (void*)recovery_body, (void*) NULL,
                      (void*)sGraphStack_top, RECOVERY_PRIORITY);
    z2_osStartThread((void*)gRecoveryThread);
}

/* End-page hook: replaces `jal Fault_WaitForInput` at 0x80083B08. 
 * Waits (capped) for a terminal recovery status, draws the status screen, 
 * then waits for 'A' (reset) or 'B' (back to first page). 
 * 'B' is a plain return: ra is the page loop's back-edge at 0x80083B10, so returning re-enters the loop with callee-saved state intact.
 */
IN_SITE1 void endpage_hook(void) {
    u32 waited = 0;

    // Wait for a terminal status, capped at ~3 s (180 x 16 ms) 
    // a dead recovery thread cannot hang the end page; timeout counts as STATUS_FAILED.
    while (gCrStatus == STATUS_SAVING) {
        if (++waited >= 180u) { 
            gCrStatus = STATUS_FAILED; 
            break; 
        }
        z2_Fault_Sleep(16);
    }

    /* Status screen: fill color plus a status line. */
    z2_FaultDrawer_SetForeColor(COLOR_WHITE);
    z2_FaultDrawer_SetBackColor(gCrStatus == STATUS_SAVED ? COLOR_GREEN : COLOR_RED);
    z2_FaultDrawer_FillScreen();
    z2_FaultDrawer_SetBackColor(COLOR_BLACK);

    z2_FaultDrawer_DrawText(64, 80,  gStrCongrat);
    z2_FaultDrawer_DrawText(64, 90,  gCrStatus == STATUS_SAVED ? gStrSaved :
                                (gCrStatus == STATUS_SKIPPED ? gStrSkipped : gStrFailed));
    z2_FaultDrawer_DrawText(64, 100, gStrThankYou);
    z2_FaultDrawer_DrawText(64, 110, gStrDebugger);

    /* Poll A / B. Pad read via the noinline helper in .site2: a direct read
     * here miscompiles under gcc 16.2 (the B test reuses v0 from the A
     * test's signed load). */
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
