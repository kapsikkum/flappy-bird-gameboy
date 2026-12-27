# Flappy Bird for Game Boy (DMG + CGB)
#
# Requires GBDK-2020 4.6.0 or newer.
# Set GBDK_HOME to your GBDK installation, e.g.:
#   make GBDK_HOME=/opt/gbdk
#   make GBDK_HOME=/tmp/gbdk-4.6.0

GBDK_HOME ?= /opt/gbdk
LCC       ?= $(GBDK_HOME)/bin/lcc

# -Wm-yc    : CGB + DMG compatible cartridge
# -Wm-yt0x03: MBC1 + RAM + battery (for the saved best score/sound setting)
# -Wm-ya1   : 8 KB SRAM
# -Wm-yo2   : 2 ROM banks (32 KB)
CFLAGS = -Wa-l -Wl-m -Wl-j -Wf--opt-code-speed -DUSE_SFR_FOR_REG \
         -Wm-yc -Wm-yt0x03 -Wm-ya1 -Wm-yo2

SRCS = main.c assets/game_assets.c
HDRS = assets/game_assets.h

all: main.gb

main.gb: $(SRCS) $(HDRS)
	$(LCC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -f main.gb main.map main.noi main.lst main.rel main.ihx main.sym main.cdb
	rm -f main.gb.ram main.gb.sav

.PHONY: all clean
