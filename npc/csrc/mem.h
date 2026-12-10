#ifndef NPC_MEM_H
#define NPC_MEM_H

#include "common.h"

extern uint8_t mrom_buf[MROM_SIZE];
extern uint8_t flash_buf[FLASH_SIZE];
extern uint8_t psram_buf[PSRAM_SIZE];
extern bool flash_loaded;

bool mem_load_mrom(const char *path);
bool mem_load_flash(const char *path);

#endif
