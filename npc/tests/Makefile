#################################
#     NPC Module Unit Tests     #
#################################

.DEFAULT_GOAL := help

### Paths & Flags ###

NPC_HOME := $(abspath ..)
VSRC     := $(NPC_HOME)/vsrc
CORE     := $(VSRC)/core
BUS      := $(VSRC)/bus
GNRL     := $(VSRC)/gnrl
PERIPH   := $(VSRC)/periph
BUILD    := $(NPC_HOME)/build/tests

SV_FLAGS := --binary --timing --assert --sv -Wall -Wno-fatal \
            -Wno-BLKSEQ -Wno-SYNCASYNCNET -Wno-TIMESCALEMOD \
            -I$(NPC_HOME)

define run_sv_tb
	mkdir -p $(BUILD)/$(1)
	verilator $(SV_FLAGS) --top-module $(2) --Mdir $(BUILD)/$(1) $(3)
	$(BUILD)/$(1)/V$(2)
endef

ALL_TESTS := primitive ifu exu lsu state idu \
             ifu-adapter ifu-adapter-integ lsu-adapter \
             router clint soc-wrapper bpu

.PHONY: help all clean $(ALL_TESTS)

help:
	@printf '%s\n' \
	  'Usage: make -C npc/tests [all | clean | <target>]' \
	  'Targets: $(ALL_TESTS)'

all: $(ALL_TESTS)

primitive:
	$(call run_sv_tb,primitive,ysyx_gnrl_buffer_tb, \
	  $(GNRL)/ysyx_gnrl_primitive.sv ysyx_gnrl_buffer_tb.sv)

ifu:
	$(call run_sv_tb,ifu,ysyx_ifu_tb, \
	  $(GNRL)/ysyx_gnrl_primitive.sv \
	  $(CORE)/ysyx_predecode.sv $(CORE)/ysyx_gshare.sv $(CORE)/ysyx_ifu.sv \
	  ysyx_ifu_tb.sv)

exu:
	$(call run_sv_tb,exu,ysyx_exu_tb, \
	  $(GNRL)/ysyx_gnrl_primitive.sv \
	  $(CORE)/ysyx_alu.sv $(CORE)/ysyx_branch.sv $(CORE)/ysyx_exu.sv \
	  ysyx_exu_tb.sv)

lsu:
	$(call run_sv_tb,lsu,ysyx_lsu_tb, \
	  $(CORE)/ysyx_lsu.sv ysyx_lsu_tb.sv)

state:
	@set -e; for profile in simulation synthesis; do \
	  defs=''; \
	  if [ "$$profile" = synthesis ]; then defs='-DSYNTHESIS -DNPC_SIM_DPI'; fi; \
	  mkdir -p "$(BUILD)/state-$$profile"; \
	  verilator --binary --timing --assert --sv -Wall -Wno-TIMESCALEMOD \
	    -I$(NPC_HOME) $$defs --top-module ysyx_architectural_state_tb \
	    --Mdir "$(BUILD)/state-$$profile" \
	    $(GNRL)/ysyx_gnrl_primitive.sv $(CORE)/ysyx_regfile.sv $(CORE)/ysyx_csr.sv \
	    ysyx_architectural_state_tb.sv; \
	  "$(BUILD)/state-$$profile/Vysyx_architectural_state_tb"; \
	done

idu:
	mkdir -p $(BUILD)/idu
	verilator --cc --exe --build --sv -Wall --top-module ysyx_idu \
	  --Mdir $(BUILD)/idu $(CORE)/ysyx_idu.sv $(CURDIR)/idu_contract_tb.cpp
	$(BUILD)/idu/Vysyx_idu

ifu-adapter:
	$(call run_sv_tb,ifu-adapter,ysyx_ifu_axi4_adapter_tb, \
	  $(BUS)/ysyx_ifu_axi4_adapter.sv ysyx_ifu_axi4_adapter_tb.sv)

ifu-adapter-integ:
	$(call run_sv_tb,ifu-adapter-integ,ysyx_ifu_axi4_adapter_integ_tb, \
	  $(GNRL)/ysyx_gnrl_primitive.sv \
	  $(CORE)/ysyx_predecode.sv $(CORE)/ysyx_gshare.sv $(CORE)/ysyx_ifu.sv \
	  $(BUS)/ysyx_ifu_axi4_adapter.sv ysyx_ifu_axi4_adapter_integ_tb.sv)

lsu-adapter:
	$(call run_sv_tb,lsu-adapter,ysyx_lsu_axi4_adapter_tb, \
	  $(BUS)/ysyx_lsu_axi4_adapter.sv ysyx_lsu_axi4_adapter_tb.sv)

router:
	$(call run_sv_tb,router,ysyx_axi4_router_tb, \
	  $(PERIPH)/ysyx_clint.sv $(BUS)/ysyx_axi4_router.sv ysyx_axi4_router_tb.sv)

clint:
	$(call run_sv_tb,clint,ysyx_clint_tb, \
	  $(PERIPH)/ysyx_clint.sv ysyx_clint_tb.sv)

soc-wrapper:
	$(call run_sv_tb,soc-wrapper,ysyx_soc_wrapper_tb, \
	  -F $(NPC_HOME)/filelist-soc.f ysyx_soc_wrapper_tb.sv)

bpu:
	python3 bpu_test.py

clean:
	rm -rf $(BUILD) $(NPC_HOME)/build/gshare-bpu
