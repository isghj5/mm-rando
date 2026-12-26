/* Shared declarations for the crash-recovery injection.
 *
 * Site 1 (.site1, boot segment) holds the fault/end-page hooks; site 2
 * (.site2/.site2d, code segment) holds the recovery thread, reset stub and
 * shared data. External game functions are the z2_* externs in
 * z64addresses.h; external data uses the raw-address macros there. The two
 * object files are resolved across sites by armips importobj (site 2 first).
 *
 * Build with -O1 only (Makefile CFLAGS): gcc 16.2 miscompiles
 * constant-address loads at -Os/-O2, and -fno-reorder-blocks is required
 * for the drain walk in CrashRecovery_Site2.c.
 */
#ifndef CRASH_RECOVERY_H
#define CRASH_RECOVERY_H

#include <z64.h>

/* Section placement. */
#define IN_SITE1  __attribute__((used, section(".site1")))  /* 0x8008633C */
#define IN_SITE2  __attribute__((used, section(".site2")))  /* 0x800E8784 */
#define IN_SITE2D __attribute__((used, section(".site2d"))) /* data, after .site2 */
#define STATUS_NOT_ATTEMPTED 0u
#define STATUS_SAVING        1u
#define STATUS_SAVED         2u
#define STATUS_FAILED        3u
#define STATUS_SKIPPED       4u

#define BTN_A 0x8000u
#define BTN_B 0x4000u

#define Z_PRIORITY_FLASHROM 13 /* drain-walk target */
#define Z_THREAD_ID_GRAPH   4  /* recovery reuses the graph thread id */
#define RECOVERY_PRIORITY   13 /* below fault (127), so pages keep drawing */

#define OSThread_PRIORITY_OFF 0x04u /* s32 OSPri (os_thread.h:33) */
#define OSThread_TLNEXT_OFF   0x0Cu /* OSThread* */

#define SramContext_SIZE 0x28u /* z64save.h:204 */

/* Reset jumps straight to bootproc (entry.s PAD_TO 0x60), not entrypoint. */
#define BOOTPROC_ENTRY 0x80080060u
/* _bootSegmentBssEnd - _bootSegmentBssStart. */
#define BOOT_BSS_SIZE 0x63B0u

/* RGBA5551 packing (8-bit r/g/b, 1-bit a). */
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

/* External data accessors (raw addresses from z64addresses.h). */
#define inputs0_press_button (*(u16*)(gFaultMgr + OFF_FaultMgr_inputs + 0x0Cu))
#define flashSaveAvailable   (*(u8*)(SaveContextAddr + OFF_SaveContext_flashSaveAvail))
#define saveFileNum         (*(s32*)(SaveContextAddr + OFF_SaveContext_fileNum))
#define play_saveBuf        (*(u8**)(GlobalContextAddr + OFF_PlayState_sramCtx + OFF_SramContext_saveBuf))

/* Our data (defined in CrashRecovery_Site2.c, .site2d). */
extern volatile u32 gCrStatus;   /* 0..4 (see STATUS_*) */
extern volatile u32 gCrAttempt;  /* telemetry only; never gates */
extern volatile u32 gResetTrace; /* reset_stub stage marker */
extern volatile u32 gEndgTrapFired; /* one-shot EnDg test-trap arming flag */
extern u8 gRecoveryThread[];     /* fresh OSThread struct (0x1B0 B) */
extern char gStrSaved[];
extern char gStrFailed[];
extern char gStrSkipped[];
extern char gStrCongrat[];
extern char gStrThankYou[];
extern char gStrDebugger[];

/* Cross-site functions. */
void spawn_hook(void);   /* Site 1 */
void endpage_hook(void); /* Site 1 */
void recovery_body(void); /* Site 2 */
void reset_stub(void);   /* Site 2 */
void endg_trap_stub(void); /* Site 2, test trap only */
/* Helpers in .site2, called from .site1 hooks; noinline on purpose. */
void set_status(u32 v);
void stop_graph_thread(void);
u16 read_inputs_btn(void);

#endif /* CRASH_RECOVERY_H */
