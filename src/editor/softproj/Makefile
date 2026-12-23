# Yours: blit wrote this once, and does not write it again. What the
# hardware says (the compiler, its flags, the startup code, the linker
# script) is in hw/hw.mk, which a new handoff writes anew.
NAME   := ${NAME}
BUILD  := build
SRC    := $(wildcard src/*.c src/*.S)
CFLAGS := -g -Os -Wall -Wextra

.DEFAULT_GOAL := all
include hw/hw.mk

OBJ := $(patsubst %,$(BUILD)/%.o,$(SRC) $(HW_SRC))
ELF := $(BUILD)/$(NAME).elf

all: $(ELF) $(HW_ALL)

$(ELF): $(OBJ) $(HW_LD)
	$(CC) $(HW_FLAGS) $(HW_LDFLAGS) $(LDFLAGS) -Wl,-Map=$(BUILD)/$(NAME).map -T $(HW_LD) $(OBJ) $(LIBS) $(HW_LIBS) -o $@
	$(SIZE) $@

$(BUILD)/%.bin: $(BUILD)/%.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/%.c.o: %.c $(HW_MK)
	@mkdir -p $(dir $@)
	$(CC) $(HW_FLAGS) $(CFLAGS) -Ihw -MMD -MP -c $< -o $@

$(BUILD)/%.S.o: %.S $(HW_MK)
	@mkdir -p $(dir $@)
	$(CC) $(HW_FLAGS) $(CFLAGS) -Ihw -MMD -MP -c $< -o $@

clean:
	rm -rf $(BUILD)

-include $(OBJ:.o=.d)
.PHONY: all clean
