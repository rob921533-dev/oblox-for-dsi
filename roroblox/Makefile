.SUFFIXES:
ifeq ($(strip $(DEVKITARM)),)
$(error "Set DEVKITARM (install devkitPro + the nds-dev group)")
endif
include $(DEVKITARM)/ds_rules

TARGET  := roroblox
LIBNDS  := $(DEVKITPRO)/libnds
CALICO  := $(DEVKITPRO)/calico
# ARM7 core: libnds 2.x uses calico's ds7_maine.elf, libnds 1.x ships default.elf
ARM7    := $(firstword $(wildcard $(CALICO)/bin/ds7_maine.elf $(LIBNDS)/default.elf))
ARCH    := -mthumb -mthumb-interwork
CFLAGS  := -g -Wall -O2 -march=armv5te -mtune=arm946e-s -fomit-frame-pointer -ffast-math $(ARCH) -D__NDS__ -DARM9 \
           -I$(LIBNDS)/include -I$(CALICO)/include
LDFLAGS := -specs=ds_arm9.specs -g $(ARCH) -Wl,-Map,$(TARGET).map -L$(LIBNDS)/lib -L$(CALICO)/lib
LIBS    := -lfat -lnds9 -lcalico_ds9 -lm

all: $(TARGET).nds

$(TARGET).elf: source/main.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) $(LIBS) -o $@

$(TARGET).nds: $(TARGET).elf
	ndstool -c $@ -9 $< -7 $(ARM7)

clean:
	rm -f $(TARGET).elf $(TARGET).nds $(TARGET).map
