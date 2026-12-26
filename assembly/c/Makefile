CC = mips64-gcc
LD = mips64-ld
OBJDUMP = mips64-objdump

CFLAGS = -march=vr4300 -mtune=vr4300 -mabi=32 -mno-gpopt -mdivide-breaks \
	-O1 -fno-reorder-blocks -mexplicit-relocs

# Compile with F3DEX2 support.
CFLAGS += -DF3DEX_GBI_2 -I../include


SOURCES := $(sort $(wildcard *.c))
SOURCES := $(filter-out Kaleido_%.c Kaleido_%.s CrashRecovery_%.c,$(SOURCES))
OBJECTS := $(patsubst %.c,%.o,$(SOURCES))

KALEIDOSRCS := $(sort $(wildcard Kaleido_*.c))
KALEIDOSRCS := $(filter Kaleido_%.c Kaleido_%.s,$(KALEIDOSRCS))
KALEIDOOBJS := $(patsubst %.c,%.o,$(KALEIDOSRCS))

OUTDIR = ../build

CRASHOBJS := CrashRecovery_Site1.o CrashRecovery_Site2.o

.PHONY: all clean bundle kaleido symbols crash

all: clean bundle kaleido symbols crash

$(OBJECTS): %.o: %.c
	$(CC) -c $< -o $@ $(CFLAGS)

$(KALEIDOOBJS): %.o: %.c
	$(CC) -c $< -o $@ $(CFLAGS)

# Crash-recovery sites: freestanding, no builtin calls (same flags as
# crash-recovery/build.sh, which is load-bearing for the drain walk).
CrashRecovery_Site1.o: CrashRecovery_Site1.c
	$(CC) -c $< -o $@ $(CFLAGS) -ffreestanding -fno-builtin

CrashRecovery_Site2.o: CrashRecovery_Site2.c
	$(CC) -c $< -o $@ $(CFLAGS) -ffreestanding -fno-builtin


$(OUTDIR)/bundle.o: $(OBJECTS)
	$(LD) -o $@ -i -L. $^

$(OUTDIR)/kaleido.o: $(KALEIDOOBJS)
	$(LD) -o $@ -i -L. $^

$(OUTDIR)/crash_site1.o: CrashRecovery_Site1.o
	$(LD) -o $@ -i -L. $^

$(OUTDIR)/crash_site2.o: CrashRecovery_Site2.o
	$(LD) -o $@ -i -L. $^


bundle: mkdir-outdir $(OUTDIR)/bundle.o

kaleido: mkdir-outdir $(OUTDIR)/kaleido.o

crash: mkdir-outdir $(OUTDIR)/crash_site1.o $(OUTDIR)/crash_site2.o

symbols: mkdir-outdir bundle
	$(OBJDUMP) -t $(OUTDIR)/bundle.o | tr -d '\015' > $(OUTDIR)/c_symbols.txt

mkdir-outdir:
	mkdir -p "$(OUTDIR)"

clean:
	rm -f *.o
