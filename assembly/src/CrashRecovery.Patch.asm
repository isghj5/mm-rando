;==================================================================================================
; Crash Recovery — emergency save-on-crash (see assembly/c/CrashRecovery.h)
; Site 2 is imported first so its .site2d data symbols (gCrStatus, strings,
; gRecoveryThread, ...) resolve for the .site1 hooks that reference them.
;==================================================================================================

; Site 2: 0x800E8784, 1820 B run (code segment, RAM)
.headersize G_CODE_DELTA
.org 0x800E8784
.area 1820
.importobj "../build/crash_site2.o"
.endarea

; Site 1: 0x8008633C, 588 B run (boot segment, always resident)
.headersize G_BOOT_DELTA
.org 0x8008633C
.area 588
.importobj "../build/crash_site1.o"
.endarea

; Hooks (boot segment)
.headersize G_BOOT_DELTA
.org 0x800839BC
    jal     spawn_hook
    nop

.org 0x80083B08
    jal     endpage_hook
    nop

; NOP'd fault-page instructions (boot segment)
.org 0x80083A04
    nop

.org 0x80083A14
    nop

.org 0x80083A1C
    nop

.org 0x80083A30
    nop

.org 0x80081F94
    nop

.org 0x80082FA4
    nop
