#include "mem.h"
#include "VysyxSoCFull__Dpi.h"

#include <stdio.h>
#include <string.h>

uint8_t mrom_buf[MROM_SIZE];
uint8_t flash_buf[FLASH_SIZE];
uint8_t psram_buf[PSRAM_SIZE];
bool flash_loaded = false;

static uint32_t read_word_le(const uint8_t *buf, size_t offset) {
  return (uint32_t)buf[offset] |
         ((uint32_t)buf[offset + 1] << 8) |
         ((uint32_t)buf[offset + 2] << 16) |
         ((uint32_t)buf[offset + 3] << 24);
}

static bool load_file(const char *path, uint8_t *dest, size_t capacity, uint8_t fill) {
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    sim_fail("Cannot open image: %s", path);
    return false;
  }

  fseek(fp, 0, SEEK_END);
  long size = ftell(fp);
  if (size <= 0 || (size_t)size > capacity) {
    fclose(fp);
    sim_fail("Empty or oversized image: %s (size=%ld, max=%zu)", path, size, capacity);
    return false;
  }

  memset(dest, fill, capacity);
  fseek(fp, 0, SEEK_SET);
  size_t nread = fread(dest, 1, (size_t)size, fp);
  fclose(fp);

  if (nread != (size_t)size) {
    sim_fail("Image read failed: %s", path);
    return false;
  }
  return true;
}

bool mem_load_mrom(const char *path) {
  return load_file(path, mrom_buf, MROM_SIZE, 0x00);
}

bool mem_load_flash(const char *path) {
  flash_loaded = load_file(path, flash_buf, FLASH_SIZE, 0xff);
  return flash_loaded;
}

/* ---------- Verilator DPI callbacks ---------- */

extern "C" void mrom_read(int raddr, int *rdata) {
  uint32_t addr = (uint32_t)raddr & ~3u;
  if (addr < MROM_BASE || addr - MROM_BASE > MROM_SIZE - 4) {
    sim_fail("mrom_read out of bounds: addr=0x%08x", addr);
    *rdata = 0;
    return;
  }
  *rdata = (int)read_word_le(mrom_buf, addr - MROM_BASE);
}

extern "C" void flash_read(int addr, int *data) {
  uint32_t off = (uint32_t)addr;
  if (!flash_loaded) {
    sim_fail("Unexpected flash_read: no --flash image loaded");
    *data = 0;
    return;
  }
  if ((uint64_t)off + 4 > FLASH_SIZE) {
    sim_fail("flash_read out of bounds: offset=0x%08x", off);
    *data = 0;
    return;
  }
  *data = (int)read_word_le(flash_buf, off);
}

extern "C" int psram_read(int addr) {
  uint32_t off = (uint32_t)addr;
  if (off >= PSRAM_SIZE) {
    sim_fail("psram_read out of bounds: offset=0x%08x", off);
    return 0;
  }
  return psram_buf[off];
}

extern "C" void psram_write(int addr, int data) {
  uint32_t off = (uint32_t)addr;
  if (off >= PSRAM_SIZE) {
    sim_fail("psram_write out of bounds: offset=0x%08x", off);
    return;
  }
  psram_buf[off] = (uint8_t)data;
}
