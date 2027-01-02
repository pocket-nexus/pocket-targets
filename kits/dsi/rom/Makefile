# The Nintendo DSi ROM: the PocketJS runtime on the ARM9 (libnds) over the C SDK archive, with the
# application bundle in the ROM's slot. kits/dsi/native.ts runs this in the devkitARM container,
# with these inputs:
#
#   POCKETJS_ROOT     the PocketJS checkout (engine/, contracts/, programs/)
#   RUNTIME_LIB       libpocket_archive.a for armv5te-none-eabi
#   QUICKJS_SOURCE    the pinned QuickJS sources (quickjs.c, cutils.c, ...)
#   PROFILE_DIR       pocket_profile.h, exported by the build
#   HOST_DIR          the target's host/ directory (main.c)
#   BUILD_DIR         the object directory
#   OUT               the ROM
#   OPT, ARCH_MODE    the optimization level and instruction set (-O3 and -marm are the speed build)
#   PROFILE=1         timing on the bottom screen (-DPOCKET_PROFILE)
#   MODULE_SOURCES    optional: the C sources of composed native modules (absolute container paths)
#   MODULE_INCLUDES   optional: their public include directories (absolute container paths)
#   MODULE_GEN        the directory of pocket_modules_gen.{h,c}, the generated module dispatcher
#   MODULE_CFLAGS     optional: the modules' own compiler flags and definitions
#
# A ROM without modules is the generic runtime: the dispatcher calls nothing.

DEVKITPRO ?= /opt/devkitpro
DEVKITARM ?= $(DEVKITPRO)/devkitARM
CALICO := $(DEVKITPRO)/calico
PREFIX := $(DEVKITARM)/bin/arm-none-eabi-
CC := $(PREFIX)gcc

POCKETJS_ROOT ?= $(CURDIR)/../../..
KIT := $(abspath $(CURDIR)/../runtime)
GUEST := $(POCKETJS_ROOT)/engine/guest-quickjs
CONTRACTS := $(POCKETJS_ROOT)/contracts/generated
RUNTIME_LIB ?= $(POCKETJS_ROOT)/target/armv5te-none-eabi/release/libpocket_archive.a
QUICKJS_SOURCE ?= $(POCKETJS_ROOT)/quickjs
PROFILE_DIR ?= $(CURDIR)
HOST_DIR ?= $(CURDIR)
BUILD_DIR ?= $(CURDIR)/build
OUT ?= $(BUILD_DIR)/runtime.nds
ELF := $(BUILD_DIR)/runtime.elf
PROFILE ?=
MODULE_SOURCES ?=
MODULE_INCLUDES ?=
MODULE_GEN ?=
MODULE_CFLAGS ?=

OPT ?= -O3
ARCH_MODE ?= -marm
ARCH := -march=armv5te -mtune=arm946e-s $(ARCH_MODE)
BUILD := $(BUILD_DIR)

CFLAGS := -g $(OPT) -std=gnu11 -Wall -Wextra -ffunction-sections -fdata-sections $(ARCH) \
  $(if $(PROFILE),-DPOCKET_PROFILE) -D__NDS__ -DARM9 -DJS_NO_NAN_BOXING -DPOCKET_QJS_BELLARD -D_GNU_SOURCE \
  -DCONFIG_VERSION='"pocketdsi"' -D__TM_GMTOFF=tm_gmtoff -include malloc.h \
  -fno-strict-aliasing -funsigned-char \
  -I$(BUILD) -I$(KIT) -I$(PROFILE_DIR) -I$(CONTRACTS) -I$(GUEST)/include \
  $(addprefix -I,$(MODULE_INCLUDES)) $(if $(MODULE_GEN),-I$(MODULE_GEN)) \
  -isystem $(QUICKJS_SOURCE) -isystem $(DEVKITPRO)/libnds/include -isystem $(CALICO)/include
# The runtime's own sources and the host must compile without warnings. The engine's guest binding
# and QuickJS are held to the same flags but not to -Werror.
OWN_CFLAGS := $(CFLAGS) -Werror
QJS_CFLAGS := -O2 -marm -march=armv5te -mtune=arm946e-s -std=gnu11 -ffunction-sections -fdata-sections \
  -w -Wno-incompatible-pointer-types -DJS_NO_NAN_BOXING -DCONFIG_VERSION='"pocketdsi"' \
  -D__TM_GMTOFF=tm_gmtoff -include malloc.h -D_GNU_SOURCE -fno-strict-aliasing -funsigned-char
LDFLAGS := -specs=$(CALICO)/share/ds9.specs $(ARCH) -Wl,--gc-sections -Wl,-Map,$(ELF).map

KIT_SOURCES := hooks.c atomics.c bundle.c package_source.c display.c present.c input.c input_source.c \
  profile.c guest.c
OBJECTS := $(addprefix $(BUILD)/,$(KIT_SOURCES:.c=.o)) $(BUILD)/main.o $(BUILD)/engine_guest.o $(BUILD)/start.o
# One object per module source, named by its full path so two files with one name do not collide.
MODULE_OBJECTS := $(foreach s,$(MODULE_SOURCES),$(BUILD)/modules/$(subst /,_,$(basename $(s))).o)
QUICKJS_OBJECTS := $(addprefix $(BUILD)/quickjs/,quickjs.o cutils.o libregexp.o libunicode.o dtoa.o)
QUICKJS_LIB := $(BUILD)/libquickjs.a
# ds9.ld places input files whose names contain .twl. in the DSi-only load region (lma9i, beside
# lma9). The runtime archive is merged into one object with that name, so its code leaves lma9 to
# the host and QuickJS.
RUNTIME_TWL := $(BUILD)/pocket_archive.twl.o

FLAGS_STAMP := $(BUILD)/cflags.stamp
.PHONY: $(FLAGS_STAMP).probe
$(FLAGS_STAMP).probe: | $(BUILD)
	@printf '%s\n' "$(CFLAGS) $(MODULE_CFLAGS) $(LDFLAGS)" > $(FLAGS_STAMP).new
	@cmp -s $(FLAGS_STAMP).new $(FLAGS_STAMP) || mv $(FLAGS_STAMP).new $(FLAGS_STAMP)
	@rm -f $(FLAGS_STAMP).new
$(FLAGS_STAMP): $(FLAGS_STAMP).probe ;

.DEFAULT_GOAL := all
.PHONY: all clean
all: $(OUT)

$(BUILD) $(BUILD)/quickjs:
	mkdir -p $@

$(BUILD)/%.o: $(KIT)/%.c $(wildcard $(KIT)/*.h) $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(OWN_CFLAGS) -c $< -o $@

$(BUILD)/main.o: $(HOST_DIR)/main.c $(wildcard $(KIT)/*.h) $(PROFILE_DIR)/pocket_profile.h $(MODULE_GEN)/pocket_modules_gen.h $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(OWN_CFLAGS) -c $< -o $@

$(BUILD)/start.o: $(KIT)/start.S $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(ARCH) -c $< -o $@

$(BUILD)/engine_guest.o: $(GUEST)/src/guest.c $(wildcard $(GUEST)/include/*.h) $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/modules:
	mkdir -p $@

# Each module source compiles with the ROM's flags; the rule is generated per source path.
$(foreach s,$(MODULE_SOURCES),$(eval $(BUILD)/modules/$(subst /,_,$(basename $(s))).o: $(s) $(FLAGS_STAMP) | $(BUILD)/modules ; $$(CC) $$(CFLAGS) $$(MODULE_CFLAGS) -c $$< -o $$@))

$(BUILD)/quickjs/%.o: $(QUICKJS_SOURCE)/%.c | $(BUILD)/quickjs
	$(CC) $(QJS_CFLAGS) -c $< -o $@

$(QUICKJS_LIB): $(QUICKJS_OBJECTS)
	$(PREFIX)ar rcsD $@ $^

$(RUNTIME_TWL): $(RUNTIME_LIB) | $(BUILD)
	$(PREFIX)ld -r --whole-archive $< -o $@

$(ELF): $(OBJECTS) $(MODULE_OBJECTS) $(RUNTIME_TWL) $(QUICKJS_LIB)
	$(CC) $(LDFLAGS) $(OBJECTS) $(MODULE_OBJECTS) $(RUNTIME_TWL) $(QUICKJS_LIB) \
	  -L$(DEVKITPRO)/libnds/lib -L$(CALICO)/lib -lnds9 -lcalico_ds9 -lm -o $@

$(OUT): $(ELF)
	mkdir -p $(dir $@)
	# DSi-exclusive header: -u, -a, -z and -p set the DSi fields, and ndstool marks the unit code 0x03.
	ndstool -c $@ -9 $< -7 $(CALICO)/bin/ds7_maine.elf -b $(CALICO)/share/nds-icon.bmp "PocketJS;DSi host;" \
	  -u 0x00030004 -a 0x00000007 -z 0x80040000 -p 0x00

clean:
	rm -rf $(BUILD)
