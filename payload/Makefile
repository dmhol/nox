ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment")
endif

include $(DEVKITARM)/base_rules

################################################################################
# Paths (overridable from CMake)
################################################################################
HEKATE_DIR ?= ../refs/hekate
BDKDIR     := $(HEKATE_DIR)/bdk
BUILDDIR   ?= build
OUTPUT     ?= $(BUILDDIR)/nox_updater.bin

IPL_LOAD_ADDR := 0x40008000

VPATH := . \
	$(HEKATE_DIR)/bootloader/libs/fatfs \
	$(BDKDIR)/libs/fatfs \
	$(dir $(wildcard $(BDKDIR)/)) \
	$(dir $(wildcard $(BDKDIR)/*/)) \
	$(dir $(wildcard $(BDKDIR)/*/*/))

# Minimal standalone BDK objects required for display + SD + FatFs + PMIC reboot
OBJS := start exception_handlers main gfx_nox heap \
	bpmp clock di i2c irq timer \
	mc sdram minerva smmu \
	gpio pinmux pmc se fuse \
	sdmmc sdmmc_driver emmc sd \
	bq24193 max17050 max7762x max77620-rtc \
	hw_init btn util \
	diskio ff ffunicode ffsystem

OBJS := $(addprefix $(BUILDDIR)/, $(addsuffix .o, $(OBJS)))

CUSTOMDEFINES := -DIPL_LOAD_ADDR=$(IPL_LOAD_ADDR)
CUSTOMDEFINES += -DBDK_MALLOC_NO_DEFRAG
CUSTOMDEFINES += -DGFX_INC='"gfx_nox.h"'
CUSTOMDEFINES += -DFFCFG_INC='"ffconf.h"'

WARNINGS := -Wall -Wsign-compare -Wno-array-bounds -Wno-stringop-overread -Wno-stringop-overflow
ARCH     := -march=armv4t -mtune=arm7tdmi -mthumb -mthumb-interwork $(WARNINGS)
CFLAGS   := $(ARCH) -Os -nostdlib -ffunction-sections -fdata-sections -fomit-frame-pointer -std=gnu11 $(CUSTOMDEFINES)
INCLUDES := -I. -I$(BDKDIR)
LDFLAGS  := $(ARCH) -nostartfiles -lgcc -Wl,--nmagic,--gc-sections -Xlinker --defsym=IPL_LOAD_ADDR=$(IPL_LOAD_ADDR)

.PHONY: all clean

all: $(OUTPUT)

$(OUTPUT): $(BUILDDIR)/nox_updater.elf
	@mkdir -p $(dir $(OUTPUT))
	@$(OBJCOPY) -S -O binary $< $@
	@SIZE=$$(wc -c < $@); \
	 echo "[nox_updater] Built $@ ($$SIZE bytes)"; \
	 if [ $$SIZE -gt 196608 ]; then \
	   echo "[nox_updater] ERROR: payload exceeds 196608 bytes IRAM limit!"; \
	   exit 1; \
	 fi

$(BUILDDIR)/nox_updater.elf: $(OBJS) link.ld
	@$(CC) $(LDFLAGS) -T link.ld $(OBJS) -o $@

$(BUILDDIR)/%.o: %.c | $(BUILDDIR)
	@$(CC) $(CFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

$(BUILDDIR)/%.o: %.S | $(BUILDDIR)
	@$(CC) $(CFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

$(BUILDDIR):
	@mkdir -p $(BUILDDIR)

clean:
	@rm -rf $(BUILDDIR)

-include $(OBJS:.o=.d)
