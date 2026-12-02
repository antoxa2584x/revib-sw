# The Switch's build: the port's three executables built with Emscripten as
# standalone WebAssembly (no JavaScript: -DPORT_NX), turned into C by wasm2c,
# and compiled with the host (port/nx/host) into one NRO with devkitA64.
# From the repository's root, in Linux or WSL 2:
#   source ~/emsdk/emsdk_env.sh
#   make -f port/nx/Makefile WABT=~/wabt-1.0.42
# Needs Emscripten 6.0.13, wabt (wasm2c) and devkitPro (devkitA64, libnx, switch-sdl2).

.DEFAULT_GOAL   := all
WABT            ?= $(HOME)/wabt-1.0.42
BUILD           ?= build/nx
OUT             := $(BUILD)/out

GAME_DIR        := src/game
RUNTIME_DIR     := port/runtime

TITLE_SRC       := VideoSys CdSys AudioSys InputSys MemorySys FileSys unk_22EE8 PackedFiles TitleMain \
                   InputControl TmdLineObj unk_25590 CameraMovie unk_25B68 unk_28A88 unk_29B0C Message \
                   FontHack unk_2B054
KIOSK_SRC       := VideoSys CdSys AudioSys InputSys MemorySys FileSys unk_22EE8 PackedFiles KioskMain \
                   InputControl TmdLineObj unk_25590 CameraMovie unk_25B68 unk_28A88 Message FontHack \
                   unk_2B054
GAME_SRC        := FbStream VideoSys CdSys AudioSys Thread InputSys MemorySys FileSys unk_22EE8 Format \
                   GameMain AudioStream SignalModule SignalAnalyzer SignalSys InputControl Parameter Game \
                   Receiver FastAllocator Forms unk_28A88 NumberVoice TitleDraw Font Title AnalysisScript \
                   Gameplay Score SceneDraw Meters RoadSelect Glue TmdLineObj unk_25590 CameraMovie \
                   ScoreMeter RandomPicks PackedFiles GameCamera Message FontHack SoundSequence unk_2B054
RUNTIME_SRC     := sys gpu gs gte cd spu pad
RUNTIME_H       := $(RUNTIME_DIR)/psx.h

# --- WebAssembly ---

EMCXX           := em++
OPT             ?= -O2
INCLUDES        := -Iport/include -Iinclude -idirafter include/psyq
GAME_FLAGS      := $(OPT) -std=gnu++17 -fsigned-char -fno-exceptions -fno-rtti -Wno-everything \
                   -DPORT -DPORT_NX -DNON_MATCHING -include port/prelude.h $(INCLUDES)
RUNTIME_FLAGS   := $(OPT) -std=gnu++17 -fno-exceptions -fno-rtti -Wall -Wno-unused-function \
                   -Wno-unused-variable -Wno-unused-parameter -DPORT -DPORT_NX $(INCLUDES)
EXPORTS         := _port_boot_main,_port_fiber_run,_port_loader_data,_port_loader_data_size,_port_loader_restored,_port_set_hq_music,_port_set_gaussian
# 16 MB of memory, which never grows: a primitive's 24-bit link (addPrim) holds any address
WASM_LDFLAGS    := $(OPT) $(WASM_EXTRA) -sSTANDALONE_WASM -sINITIAL_MEMORY=16MB -sALLOW_MEMORY_GROWTH=0 -sSTACK_SIZE=256KB \
                   -sERROR_ON_UNDEFINED_SYMBOLS=0 -sEXPORTED_FUNCTIONS=$(EXPORTS) --no-entry

# $(1): the module, $(2): its sources' list, $(3): its define
define exe
$(1)_OBJ := $$(addprefix $(BUILD)/$(1)/game/,$$(addsuffix .o,$$($(2)_SRC))) \
            $(BUILD)/$(1)/boot.o \
            $$(addprefix $(BUILD)/$(1)/runtime/,$$(addsuffix .o,$$(RUNTIME_SRC)))

$(BUILD)/$(1)/game/%.o: $(GAME_DIR)/%.cpp port/prelude.h
	@mkdir -p $$(dir $$@)
	$(EMCXX) $(GAME_FLAGS) $(3) -Dmain=port_game_main -c $$< -o $$@

$(BUILD)/$(1)/boot.o: port/src/boot.cpp port/prelude.h $(RUNTIME_H)
	@mkdir -p $$(dir $$@)
	$(EMCXX) $(GAME_FLAGS) $(3) -I$(GAME_DIR) -c $$< -o $$@

$(BUILD)/$(1)/runtime/%.o: $(RUNTIME_DIR)/%.cpp $(RUNTIME_H)
	@mkdir -p $$(dir $$@)
	$(EMCXX) $(RUNTIME_FLAGS) $(3) -c $$< -o $$@

$(BUILD)/$(1).wasm: $$($(1)_OBJ) port/nx/Makefile
	$(EMCXX) $$($(1)_OBJ) $(WASM_LDFLAGS) -o $$@

$(BUILD)/gen/$(1).c: $(BUILD)/$(1).wasm
	@mkdir -p $$(dir $$@)
	$(WABT)/bin/wasm2c --module-name=$(1) $$< -o $$@
endef

$(eval $(call exe,title,TITLE,))
$(eval $(call exe,game,GAME,-DGAME))
$(eval $(call exe,kiosk,KIOSK,-DKIOSK))

GEN             := $(BUILD)/gen/title.c $(BUILD)/gen/game.c $(BUILD)/gen/kiosk.c
wasm: $(GEN)

# --- the Switch ---

DEVKITPRO       ?= /opt/devkitpro
export DEVKITPRO
PORTLIBS        := $(DEVKITPRO)/portlibs/switch
NXCC            := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-gcc
NXCXX           := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-g++
HOST_DIR        := port/nx/host
WASM2C_DIR      := $(WABT)/share/wabt/wasm2c

APP_TITLE       := Vib-Ribbon
APP_AUTHOR      := NanaOn-Sha / revib / Switch port
APP_VERSION     := 0.1.0

NX_ARCH         := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
# wasm2c's runtime without mmap() or signals: the memory's bounds checked by the code
NX_DEFS         := -D__SWITCH__ -DWASM_RT_USE_MMAP=0 -DWASM_RT_MEMCHECK_BOUNDS_CHECK=1 \
                   -DWASM_RT_SKIP_SIGNAL_RECOVERY=1 -DWASM_RT_NONCONFORMING_UNCHECKED_STACK_EXHAUSTION=1
NX_INCLUDES     := -isystem $(DEVKITPRO)/libnx/include -I$(PORTLIBS)/include -I$(HOST_DIR)/compat \
                   -I$(WABT)/include -I$(WASM2C_DIR) -I$(BUILD)/gen
NX_CFLAGS       := -O2 -g -ffunction-sections -fdata-sections $(NX_ARCH) $(NX_DEFS) $(NX_INCLUDES) \
                   -include $(HOST_DIR)/compat/wasm-nx.h
NX_CXXFLAGS     := $(NX_CFLAGS) -std=gnu++17 -fno-exceptions -fno-rtti -Wall -Wno-unused-parameter
NX_LDFLAGS      := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(NX_ARCH) -Wl,--gc-sections \
                   -Wl,-Map,$(BUILD)/vibribbon.map
NX_LIBS         := -L$(PORTLIBS)/lib -lSDL2 -lEGL -lGLESv2 -lglapi -ldrm_nouveau -L$(DEVKITPRO)/libnx/lib -lnx -lm

NX_OBJ          := $(BUILD)/switch/title.o $(BUILD)/switch/game.o $(BUILD)/switch/kiosk.o \
                   $(BUILD)/switch/wasm-rt-impl.o $(BUILD)/switch/wasm-rt-mem-impl.o $(BUILD)/switch/wasm-rt-exceptions-impl.o \
                   $(BUILD)/switch/main.o $(BUILD)/switch/video.o $(BUILD)/switch/disc.o $(BUILD)/switch/ua.o $(BUILD)/switch/picker.o $(BUILD)/switch/codecs.o $(BUILD)/switch/fiber.o

$(BUILD)/switch/%.o: $(BUILD)/gen/%.c
	@mkdir -p $(dir $@)
	$(NXCC) $(NX_CFLAGS) -w -c $< -o $@

$(BUILD)/switch/%.o: $(WASM2C_DIR)/%.c
	@mkdir -p $(dir $@)
	$(NXCC) $(NX_CFLAGS) -w -c $< -o $@

$(BUILD)/switch/main.o: $(HOST_DIR)/main.cpp $(HOST_DIR)/host.h $(GEN)
	@mkdir -p $(dir $@)
	$(NXCXX) $(NX_CXXFLAGS) -c $< -o $@

$(BUILD)/switch/%.o: $(HOST_DIR)/%.cpp $(HOST_DIR)/host.h
	@mkdir -p $(dir $@)
	$(NXCXX) $(NX_CXXFLAGS) -c $< -o $@

$(BUILD)/switch/codecs.o: $(HOST_DIR)/codecs.c
	@mkdir -p $(dir $@)
	$(NXCC) $(NX_CFLAGS) -w -c $< -o $@

$(BUILD)/switch/fiber.o: $(HOST_DIR)/fiber.s
	@mkdir -p $(dir $@)
	$(NXCC) $(NX_ARCH) -c $< -o $@

$(BUILD)/vibribbon.elf: $(NX_OBJ)
	$(NXCXX) $(NX_LDFLAGS) $(NX_OBJ) $(NX_LIBS) -o $@

$(BUILD)/vibribbon.nacp: port/nx/Makefile
	$(DEVKITPRO)/tools/bin/nacptool --create "$(APP_TITLE)" "$(APP_AUTHOR)" "$(APP_VERSION)" $@

$(OUT)/vibribbon.nro: $(BUILD)/vibribbon.elf $(BUILD)/vibribbon.nacp $(wildcard port/nx/icon.jpg) port/nx/romfs/ua.bin
	@mkdir -p $(dir $@)
	$(DEVKITPRO)/tools/bin/elf2nro $< $@ --nacp=$(BUILD)/vibribbon.nacp --romfsdir=port/nx/romfs $(if $(wildcard port/nx/icon.jpg),--icon=port/nx/icon.jpg)

all: $(OUT)/vibribbon.nro

clean:
	rm -rf $(BUILD)

.PHONY: all wasm clean

# --- the same executables on Linux, without a screen, for testing (port/nx/test/headless.cpp) ---

HL_FLAGS        := -O1 -g -I$(WABT)/include -I$(WASM2C_DIR) -I$(BUILD)/gen -DWASM_RT_USE_MMAP=0 \
                   -DWASM_RT_MEMCHECK_BOUNDS_CHECK=1 -DWASM_RT_SKIP_SIGNAL_RECOVERY=1 \
                   -DWASM_RT_NONCONFORMING_UNCHECKED_STACK_EXHAUSTION=1
HL_OBJ          := $(addprefix $(BUILD)/headless/,title.o game.o kiosk.o wasm-rt-impl.o wasm-rt-mem-impl.o \
                   wasm-rt-exceptions-impl.o codecs.o disc.o ua.o headless.o)

$(BUILD)/headless/%.o: $(BUILD)/gen/%.c
	@mkdir -p $(dir $@)
	gcc $(HL_FLAGS) -w -c $< -o $@
$(BUILD)/headless/%.o: $(WASM2C_DIR)/%.c
	@mkdir -p $(dir $@)
	gcc $(HL_FLAGS) -w -c $< -o $@
$(BUILD)/headless/codecs.o: $(HOST_DIR)/codecs.c
	@mkdir -p $(dir $@)
	gcc $(HL_FLAGS) -w -c $< -o $@
$(BUILD)/headless/%.o: $(HOST_DIR)/%.cpp $(HOST_DIR)/host.h
	@mkdir -p $(dir $@)
	g++ $(HL_FLAGS) -std=gnu++17 -c $< -o $@
$(BUILD)/headless/headless.o: port/nx/test/headless.cpp $(HOST_DIR)/host.h $(GEN)
	@mkdir -p $(dir $@)
	g++ $(HL_FLAGS) -std=gnu++17 -c $< -o $@
$(BUILD)/headless/headless: $(HL_OBJ)
	g++ $(HL_OBJ) -lm -o $@

headless: $(BUILD)/headless/headless
.PHONY: headless
