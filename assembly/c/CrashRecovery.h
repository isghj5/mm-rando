/* ============================================================================
 * CrashRecovery.h — shared declarations for the crash-recovery sites.
 *
 * Ported from crash-recovery/crash_recovery.c. External functions are the
 * z2_* externs in z64addresses.h (resolved by armips via Symbols.asm);
 * external data uses the raw-address macros in z64addresses.h. Our own
 * data/functions live in the .site1/.site2/.site2d sections and are
 * resolved across the two object files by armips importobj (site2 is
 * imported first in CrashRecovery.Patch.asm).
 *
 * Build with -O1 only (see assembly/c/Makefile): gcc 16.2 miscompiles
 * constant-address loads at -Os/-O2.
 * ========================================================================= */
#ifndef CRASH_RECOVERY_H
#define CRASH_RECOVERY_H

#include <z64.h>

/* ---- section placement macros ------------------------------------------ */
#define IN_SITE1  __attribute__((used, section(".site1")))  /* 0x8008633C, 588 B */
#define IN_SITE2  __attribute__((used, section(".site2")))  /* 0x800E8784, code */
#define IN_SITE2D __attribute__((used, section(".site2d"))) /* 0x800E8784, data */

/* ---- constants (from crash_recovery.c) --------------------------------- */
#define STATUS_NOT_ATTEMPTED 0u
#define STATUS_SAVING        1u
#define STATUS_SAVED         2u
#define STATUS_FAILED        3u
#define STATUS_SKIPPED       4u

#define BTN_A 0x8000u
#define BTN_B 0x4000u

#define Z_PRIORITY_FLASHROM 13 /* drain-walk target (z64thread.h) */
#define Z_THREAD_ID_GRAPH   4  /* recovery reuses the graph thread id */
#define RECOVERY_PRIORITY   13 /* < fault(127), runs while fault waits */

#define OSThread_PRIORITY_OFF 0x04u /* s32 OSPri (os_thread.h:33) */
#define OSThread_TLNEXT_OFF   0x0Cu /* OSThread* */

#define SramContext_SIZE 0x28u /* z64save.h:204 */

/* Boot restart target: bootproc (entry.s PAD_TO 0x60). */
#define BOOTPROC_ENTRY 0x80080060u
/* bootSegmentBssSize = _bootSegmentBssEnd - _bootSegmentBssStart (0x63B0 B). */
#define BOOT_BSS_SIZE 0x63B0u

/* GPACK_RGBA5551 (PR/gbi.h:218): 8-bit r/g/b, 1-bit a */
#define GPACK5551(r, g, b, a)           ((((r) << 8) & 0xF800) | (((g) << 3) & 0x07C0) | \
                                         (((b) >> 2) & 0x003E) | ((a) & 1))
#define COLOR_WHITE  GPACK5551(255, 255, 255, 1)
#define COLOR_RED    GPACK5551(240,   0,   0, 1) /* mirrors Fault_FillScreenRed */
#define COLOR_GREEN  GPACK5551(  0, 240,   0, 1)
#define COLOR_BLACK  GPACK5551(  0,   0,   0, 0)

/* ---- struct offsets ----------------------------------------------------- */
#define OFF_FaultMgr_faultedThread 0x7D0u /* OSThread* (fault.h:99) */
#define OFF_FaultMgr_inputs        0x7E4u /* Input[4]   (fault.h:104) */
#define OFF_SaveContext_flashSaveAvail 0x3F3Fu /* u8 (z64save.h:465) */
#define OFF_SaveContext_fileNum         0x3CA0u /* s32 (z64save.h:361); 0xFF = none */
#define OFF_PlayState_sramCtx     0x46B8u /* SramContext (z64play.h:58) */
#define OFF_SramContext_saveBuf   0x04u   /* u8* (z64save.h:195) */

/* ---- external data accessors (raw addresses from z64addresses.h) -------- */
/* Input[0] press button (u16) @ gFaultMgr + inputs + 0x0C. */
#define inputs0_press_button (*(u16*)(gFaultMgr + OFF_FaultMgr_inputs + 0x0Cu))
#define flashSaveAvailable   (*(u8*)(SaveContextAddr + OFF_SaveContext_flashSaveAvail))
#define saveFileNum         (*(s32*)(SaveContextAddr + OFF_SaveContext_fileNum))
#define play_saveBuf        (*(u8**)(GlobalContextAddr + OFF_PlayState_sramCtx + OFF_SramContext_saveBuf))

/* ---- our data (defined in CrashRecovery_Site2.c, .site2d) --------------- */
extern volatile u32 gCrStatus;   /* 0..4 (see STATUS_*) */
extern volatile u32 gCrAttempt;  /* telemetry: recovery attempts */
extern volatile u32 gResetTrace; /* reset_stub stage marker */
extern volatile u32 gEndgTrapFired; /* one-shot EnDg trap arming flag */
extern u8 gRecoveryThread[];     /* fresh OSThread struct (0x1B0 B) */
extern char gStrSaved[];
extern char gStrFailed[];
extern char gStrSkipped[];
extern char gStrCongrat[];
extern char gStrThankYou[];
extern char gStrDebugger[];

/* ---- cross-site functions ---------------------------------------------- */
/* Site 1 (CrashRecovery_Site1.c). */
void spawn_hook(void);
void endpage_hook(void);
/* Site 2 (CrashRecovery_Site2.c). */
void recovery_body(void);
void reset_stub(void);
void endg_trap_stub(void);
/* Helpers defined in .site2, called from .site1 hooks (noinline). */
void set_status(u32 v);
void stop_graph_thread(void);
u16 read_inputs_btn(void);

#endif /* CRASH_RECOVERY_H */
