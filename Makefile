.RECIPEPREFIX := >
TARGET  := roroblox
CC      := $(DEVKITARM)/bin/arm-none-eabi-gcc
CALICO  := $(DEVKITPRO)/calico
LIBNDS  := $(DEVKITPRO)/libnds
ARM7    := $(firstword $(wildcard $(CALICO)/bin/ds7_maine.elf $(LIBNDS)/default.elf))
ARCH    := -march=armv5te -mtune=arm946e-s -mthumb
CFLAGS  := -g -Wall -O2 -fomit-frame-pointer $(ARCH) -D__NDS__ -DARM9 -DLUA_32BITS=1 -Ilua -I$(LIBNDS)/include -I$(CALICO)/include
LDFLAGS := -specs=$(CALICO)/share/ds9.specs -g $(ARCH) -L$(LIBNDS)/lib -L$(CALICO)/lib
LIBS    := -lfat -lnds9 -lcalico_ds9 -lm
LUASRC  := $(addprefix lua/,lapi.c lauxlib.c lbaselib.c lcode.c lcorolib.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c lmathlib.c lmem.c lobject.c lopcodes.c lparser.c lstate.c lstring.c lstrlib.c ltable.c ltablib.c ltm.c lundump.c lutf8lib.c lvm.c lzio.c)

all: $(TARGET).nds

$(TARGET).elf: source/main.c $(LUASRC)
> $(CC) $(CFLAGS) -Wno-stringop-truncation source/main.c $(LUASRC) $(LDFLAGS) $(LIBS) -o $@

$(TARGET).nds: $(TARGET).elf
> $(DEVKITPRO)/tools/bin/ndstool -c $@ -9 $< -7 $(ARM7) $(if $(wildcard icon.bmp),-b icon.bmp "Roroblox;Roblox-like for DSi;Play your places",)

clean:
> rm -f $(TARGET).elf $(TARGET).nds
