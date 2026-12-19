.RECIPEPREFIX := >
TARGET  := roroblox
CC      := $(DEVKITARM)/bin/arm-none-eabi-gcc
CALICO  := $(DEVKITPRO)/calico
LIBNDS  := $(DEVKITPRO)/libnds
ARM7    := $(firstword $(wildcard $(CALICO)/bin/ds7_maine.elf $(LIBNDS)/default.elf))
ARCH    := -march=armv5te -mtune=arm946e-s -mthumb
CFLAGS  := -g -Wall -O2 -ffast-math -fomit-frame-pointer $(ARCH) -D__NDS__ -DARM9 -I$(LIBNDS)/include -I$(CALICO)/include
LDFLAGS := -specs=$(CALICO)/share/ds9.specs -g $(ARCH) -L$(LIBNDS)/lib -L$(CALICO)/lib
LIBS    := -lfat -lnds9 -lcalico_ds9 -lm

all: $(TARGET).nds

$(TARGET).elf: source/main.c
> $(CC) $(CFLAGS) $< $(LDFLAGS) $(LIBS) -o $@

$(TARGET).nds: $(TARGET).elf
> $(DEVKITPRO)/tools/bin/ndstool -c $@ -9 $< -7 $(ARM7)

clean:
> rm -f $(TARGET).elf $(TARGET).nds
