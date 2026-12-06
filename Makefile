export PATH := $(DEVKITPRO)/devkitARM/bin:$(DEVKITPRO)/tools/bin:$(PATH)

TARGET          := nullscape3ds
APP_TITLE       := Nullscape 3DS
APP_DESCRIPTION := Collect, rush, escape
APP_AUTHOR      := Homebrew

LIBCTRU := $(DEVKITPRO)/libctru
ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS  := -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH) \
           -I$(LIBCTRU)/include -I$(DEVKITPRO)/portlibs/3ds/include -D__3DS__
LDFLAGS := -specs=3dsx.specs -g $(ARCH) -L$(LIBCTRU)/lib -L$(DEVKITPRO)/portlibs/3ds/lib
LIBS    := -lcitro2d -lcitro3d -lctru -lm

all: $(TARGET).3dsx

$(TARGET).elf: main.c
	arm-none-eabi-gcc $(CFLAGS) $< $(LDFLAGS) $(LIBS) -o $@

$(TARGET).smdh: icon.png
	smdhtool --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" icon.png $@

$(TARGET).3dsx: $(TARGET).elf $(TARGET).smdh
	3dsxtool $< $@ --smdh=$(TARGET).smdh

clean:
	rm -f $(TARGET).elf $(TARGET).3dsx $(TARGET).smdh $(TARGET).cia banner.bnr icon.icn
