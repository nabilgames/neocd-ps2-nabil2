EE_BIN = neocd.elf

EE_OBJS = neocd.o pd4990a.o \
	  cpu_68k/cpu68k.o cpu_68k/mc68000/neocd68k.o \
	  cpu_68k/mc68000/m68kcpu.o cpu_68k/mc68000/m68kopac.o \
	  cpu_68k/mc68000/m68kopdm.o cpu_68k/mc68000/m68kopnz.o cpu_68k/mc68000/m68kops.o \
	  cpu_z80/z80intrf.o cpu_z80/cz80/cz80.o cpu_z80/mamez80/z80.o \
	  misc/misc.o misc/timer.o \
	  input/input.o \
	  memory/memory.o memory/bios.o memory/sysmem.o \
	  save/mc.o save/ngcdIcn.o \
	  gui/menu.o gui/ps2print.o \
	  sound/sound.o sound/2610intf.o sound/ay8910.o \
	  sound/fm.o sound/ymdeltat.o \
	  sound/timer.o static/audsrvIrx.o static/freesdIrx.o \
	  video/video.o video/draw.o video/spr.o video/draw_fix.o video/video_util.o \
	  cdrom/cdrom.o cdrom/cdvd_rpc.o cdaudio/cdaudio.o \
	  unzip/unzip.o unzip/zfile.o

EE_CFLAGS += -O2 -std=gnu89 -fcommon -Wno-error -funsigned-char -fno-exceptions -EL \
	     -DINLINE="inline" -DNEWLIB_PORT_AWARE -Dtimer_gettime=neocd_timer_gettime \
	     -DLSB_FIRST -DROM_PADMAN \
	     -DCPU68K_USE_MUSASHI -DCPUZ80_MAMEZ80_CORE

EE_INCS += -I. -I./gs -I./cpu_68k -I./cpu_68k/mc68000 -I$(PS2SDK)/ports/include -I$(PS2SDK)/ports/include/zlib -I$(PS2SDK)/sbv/include

EE_LDFLAGS += -L$(PS2SDK)/sbv/lib -L$(PS2SDK)/ports/lib -L./static
EE_LIBS += -lpatches -lgs -laudsrv -lc -lm -lz -lcdvd -lmc -lpad -lgcc

all: $(EE_BIN)

clean:
	@rm -f $(EE_BIN) $(EE_OBJS)

static/freesdIrx.o: $(PS2SDK)/iop/irx/freesd.irx
	bin2c $< static/freesdIrx.c freesdIrx
	$(EE_CC) $(EE_CFLAGS) -c static/freesdIrx.c -o $@

static/audsrvIrx.o: $(PS2SDK)/iop/irx/audsrv.irx
	bin2c $< static/audsrvIrx.c audsrvIrx
	$(EE_CC) $(EE_CFLAGS) -c static/audsrvIrx.c -o $@

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
