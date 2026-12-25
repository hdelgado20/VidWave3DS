# Makefile para VidWave 3DS (devkitPro + libctru)
# Requiere la variable de entorno DEVKITPRO, por ejemplo: export DEVKITPRO=/opt/devkitpro
 
ifeq ($(strip $(DEVKITPRO)),)
$(error "Define DEVKITPRO antes de compilar (por ejemplo: export DEVKITPRO=/opt/devkitpro)")
endif
 
DEVKITARM ?= $(DEVKITPRO)/devkitARM
CTRULIB   := $(DEVKITPRO)/libctru
CC        := $(DEVKITARM)/bin/arm-none-eabi-gcc
TOOL3DSX  := $(DEVKITPRO)/tools/bin/3dsxtool
 
TARGET  := vidwave3ds
SOURCES := source
BUILD   := build
 
ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
PORTLIBS := $(DEVKITPRO)/portlibs/3ds
INCLUDE  := -I$(SOURCES) -I$(SOURCES)/helix -I$(CTRULIB)/include -I$(PORTLIBS)/include
CFLAGS   := -g -Wall -O2 -std=gnu11 -mword-relocations -ffunction-sections -D__3DS__ -DARDUINO $(ARCH) $(INCLUDE)
LDFLAGS  := -specs=3dsx.specs -g $(ARCH)
LIBPATHS := -L$(CTRULIB)/lib -L$(PORTLIBS)/lib
LIBS     := -lcitro2d -lcitro3d -lctru -lm
 
OBJS := $(patsubst $(SOURCES)/%.c,$(BUILD)/%.o,$(wildcard $(SOURCES)/*.c $(SOURCES)/helix/*.c))
 
.PHONY: all clean
 
all: $(TARGET).3dsx
 
$(BUILD)/%.o: $(SOURCES)/%.c $(wildcard $(SOURCES)/*.h $(SOURCES)/helix/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
 
$(TARGET).elf: $(OBJS)
	$(CC) $(LDFLAGS) $(OBJS) $(LIBPATHS) $(LIBS) -o $@
 
$(TARGET).smdh: icon.png
	$(DEVKITPRO)/tools/bin/smdhtool --create "VidWave 3DS" "VidWave for Nintendo 3DS" "VidWave3DS" $< $@

$(TARGET).3dsx: $(TARGET).elf $(TARGET).smdh
	$(TOOL3DSX) $< $@ --smdh=$(TARGET).smdh
 
clean:
	rm -rf $(BUILD) $(TARGET).elf $(TARGET).3dsx $(TARGET).smdh $(TARGET).bnr $(TARGET).cia

# ---- CIA (necesita makerom y bannertool en el PATH) ----
.PHONY: cia
cia: $(TARGET).cia

$(TARGET).bnr: cia/banner.png cia/silence.wav
	bannertool makebanner -i cia/banner.png -a cia/silence.wav -o $@

$(TARGET).cia: $(TARGET).elf $(TARGET).smdh $(TARGET).bnr cia/app.rsf
	makerom -f cia -o $@ -elf $(TARGET).elf -rsf cia/app.rsf -icon $(TARGET).smdh -banner $(TARGET).bnr -exefslogo -target t
