#############################
#     NPC SoC Simulator     #
#############################

.DEFAULT_GOAL := help

### 1. Configuration ###
NPC_HOME := $(abspath .)
SOC_HOME := $(abspath ../ysyxSoC)
NEMU_REF := $(abspath ../nemu/build/ysyxsoc-ref/nemu-ysyxsoc-ref.so)

# Unified boot/layout selector shared with AM: flash-sram | flash-psram | mrom
# Hardware note: flash-sram and flash-psram share the same Flash simulator
# (reset PC = 0x30000000); only the default software image differs.
SOC_BOOT ?= flash-sram
DIFF     ?= 0
TRACE    ?= 0
ARGS     ?=

ifeq ($(SOC_BOOT),mrom)
  BUILD_DIR  := $(NPC_HOME)/build/mrom
  BOOT_FLAGS :=
  BOOT_ARG   := --mrom
else ifneq ($(filter $(SOC_BOOT),flash-sram flash-psram),)
  BUILD_DIR  := $(NPC_HOME)/build/flash
  BOOT_FLAGS := -DNPC_FLASH_BOOT
  BOOT_ARG   := --flash
else
  $(error SOC_BOOT must be flash-sram, flash-psram, or mrom (got: $(SOC_BOOT)))
endif

IMG ?= $(abspath ../am-kernels/tests/cpu-tests/build/dummy-riscv32e-ysyxsoc-$(SOC_BOOT).bin)

### 2. Sources & Artifacts  ###
TOP_MODULE := ysyxSoCFull
FILELIST   := $(NPC_HOME)/filelist-soc.f
SOC_RTL    := $(SOC_HOME)/build/ysyxSoCFull.v
SOC_PERIPH := $(shell find $(SOC_HOME)/perip -name '*.v' | sort)
RTL_SRCS   := $(abspath $(shell sed -e '/^[[:space:]]*\#/d' -e '/^[[:space:]]*$$/d' $(FILELIST)))
SIM_SRCS   := $(NPC_HOME)/sim/soc_monitor.sv
CSRC       := $(NPC_HOME)/csrc/main.cpp $(NPC_HOME)/csrc/mem.cpp \
              $(NPC_HOME)/csrc/uart.cpp $(NPC_HOME)/csrc/timer.cpp \
              $(NPC_HOME)/csrc/difftest.cpp
CHDR       := $(wildcard $(NPC_HOME)/csrc/*.h)
VBIN       := $(BUILD_DIR)/V$(TOP_MODULE)

### 3. Verilator Flags  ###
VFLAGS := --cc --exe --build -j 2 --sv --timing --assert --trace-fst \
          --timescale-override 1ns/1ps \
          -Wall -Wno-fatal -Wno-SYNCASYNCNET \
          -Werror-WIDTH -Werror-PINMISSING -Werror-PINNOTFOUND \
          -Werror-LATCH -Werror-UNOPTFLAT -Werror-UNDRIVEN \
          --top-module $(TOP_MODULE) \
          -I$(SOC_HOME)/perip/uart16550/rtl \
          -I$(SOC_HOME)/perip/spi/rtl \
          -F $(FILELIST) $(SOC_RTL) $(SOC_PERIPH) $(SIM_SRCS) $(CSRC) \
          $(BOOT_FLAGS) \
          -CFLAGS '-std=c++17 -Wall -Wextra $(BOOT_FLAGS)' \
          -LDFLAGS '-ldl' \
          --Mdir $(BUILD_DIR)

RUN_DEPS := $(VBIN)
RUN_ARGS := $(BOOT_ARG) "$(IMG)"
ifeq ($(DIFF),1)
  RUN_DEPS += soc-ref
  RUN_ARGS += --diff "$(NEMU_REF)"
endif
ifeq ($(TRACE),1)
  RUN_ARGS += --trace "$(BUILD_DIR)/wave.fst"
endif
RUN_ARGS += $(ARGS)

### 4. Targets ##
.PHONY: help build run sim soc-ref soc-verilog lint clean

help:
	@printf '%s\n' \
	  'Usage:' \
	  '  make build [SOC_BOOT=flash-sram|flash-psram|mrom]' \
	  '  make run   [SOC_BOOT=flash-sram|flash-psram|mrom] [IMG=path.bin] [DIFF=0|1] [TRACE=0|1] [ARGS="..."]' \
	  '  make soc-ref       Build NEMU ysyxSoC DiffTest reference library' \
	  '  make soc-verilog   Regenerate ysyxSoCFull.v from Chisel' \
	  '  make lint          Lint CPU RTL (filelist-soc.f)' \
	  '  make clean         Remove npc/build' \
	  'Module unit tests live in tests/Makefile (run: make -C tests).'

$(SOC_RTL):
	$(MAKE) -C $(SOC_HOME) verilog

soc-verilog:
	$(MAKE) -C $(SOC_HOME) verilog

soc-ref:
	$(MAKE) -C ../nemu -f scripts/ysyxsoc-ref.mk

$(VBIN): $(SOC_RTL) $(RTL_SRCS) $(SOC_PERIPH) $(SIM_SRCS) $(CSRC) $(CHDR) $(FILELIST)
	mkdir -p $(BUILD_DIR)
	verilator $(VFLAGS)

build: $(VBIN)

run: $(RUN_DEPS)
	@test -f "$(IMG)" || { \
	  echo "Image not found: $(IMG)"; \
	  echo "Build it with: make -C ../am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc SOC_BOOT=$(SOC_BOOT) ALL=dummy image"; \
	  exit 1; \
	}
	$(VBIN) $(RUN_ARGS)

sim: run

lint:
	verilator --lint-only --sv --assert -Wall -Wno-fatal --top-module ysyx_25030087 -F $(FILELIST)

clean:
	rm -rf $(NPC_HOME)/build
