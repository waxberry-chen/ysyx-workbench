# Standalone SoC emulator. Run from nemu/ with make -f scripts/ysyxsoc.mk
OUT := build/ysyxsoc
SRCS := src/platform/ysyxsoc.c src/memory/vaddr.c \
        src/isa/riscv32/inst.c src/isa/riscv32/system/intr.c
OBJS := $(patsubst %.c,$(OUT)/obj/%.o,$(SRCS))
CFLAGS := -O2 -g -Wall -Wextra -D__GUEST_ISA__=riscv32 \
          -I$(OUT)/obj -Iinclude -Isrc/isa/riscv32/include

$(OUT)/nemu-ysyxsoc: $(OBJS)
	$(CC) $^ -o $@

$(OUT)/obj/generated/autoconf.h: configs/ysyxsoc.h
	mkdir -p $(@D)
	cp $< $@

$(OUT)/obj/%.o: %.c $(OUT)/obj/generated/autoconf.h scripts/ysyxsoc.mk
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d)
