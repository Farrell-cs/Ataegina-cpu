#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Simulated 64 MB DDR3 backing store mapped at 0x10000000 - 0x13FFFFFF */
#define DDR3_BASE 0x10000000U
#define DDR3_SIZE (64U * 1024U * 1024U)
#define KBD_STATE_ADDR 0x10FF0000U
#define KBD_MAGIC      0x4B42U

static uint8_t *g_ddr = NULL;
static int g_initialized = 0;
static int g_kbd_active = 0;
static uint16_t g_kbd_mask = 0;

void ddr3_sim_set_kbd_mask(uint16_t mask) {
    g_kbd_active = 1;
    g_kbd_mask = mask;
}

static void load_file_into_ddr(const char *path, uint32_t addr) {
    if (addr < DDR3_BASE || addr >= DDR3_BASE + DDR3_SIZE) {
        fprintf(stderr, "[ddr3_sim] Address 0x%08X out of simulated DDR3 range (0x%08X..0x%08X)\n",
                addr, DDR3_BASE, DDR3_BASE + DDR3_SIZE - 1U);
        return;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "[ddr3_sim] Warning: could not open '%s'\n", path);
        return;
    }
    uint32_t offset = addr - DDR3_BASE;
    uint32_t max_bytes = DDR3_SIZE - offset;
    size_t n = fread(g_ddr + offset, 1, max_bytes, f);
    fclose(f);
    printf("[ddr3_sim] Loaded %zu bytes from %s -> 0x%08X\n", n, path, addr);
    fflush(stdout);
}

static void ddr3_ensure_init(void) {
    if (g_initialized) return;
    g_initialized = 1;

    g_ddr = (uint8_t *)calloc(DDR3_SIZE, 1);
    if (!g_ddr) {
        fprintf(stderr, "[ddr3_sim] Out of memory allocating %u MB simulated DDR3\n",
                DDR3_SIZE / (1024U * 1024U));
        exit(1);
    }

    const char *spec = getenv("DDR3_SIM_LOAD");
    if (!spec || spec[0] == '\0') {
        return;
    }

    /* Parse semicolon-separated entries: "path@0x10000000;path2@0x10200000" */
    char *copy = strdup(spec);
    if (!copy) return;

    char *p = copy;
    while (p && *p) {
        char *semi = strchr(p, ';');
        if (semi) *semi = '\0';

        char *at = strrchr(p, '@');
        if (at && at != p) {
            *at = '\0';
            uint32_t addr = (uint32_t)strtoul(at + 1, NULL, 0);
            load_file_into_ddr(p, addr);
        }

        p = semi ? (semi + 1) : NULL;
    }

    free(copy);
}

int32_t c_ddr3_read32(int32_t addr_i) {
    ddr3_ensure_init();
    uint32_t addr = ((uint32_t)addr_i) & ~3U;
    if (addr == KBD_STATE_ADDR && g_kbd_active) {
        return (int32_t)(((uint32_t)KBD_MAGIC << 16) | (uint32_t)g_kbd_mask);
    }
    if (addr < DDR3_BASE || addr + 4U > DDR3_BASE + DDR3_SIZE) {
        return 0;
    }
    uint32_t off = addr - DDR3_BASE;
    uint32_t val =
        ((uint32_t)g_ddr[off + 0]) |
        ((uint32_t)g_ddr[off + 1] << 8) |
        ((uint32_t)g_ddr[off + 2] << 16) |
        ((uint32_t)g_ddr[off + 3] << 24);
    return (int32_t)val;
}

void c_ddr3_write32(int32_t addr_i, int32_t data_i, int32_t wstrb_i) {
    ddr3_ensure_init();
    uint32_t addr = ((uint32_t)addr_i) & ~3U;
    if (addr < DDR3_BASE || addr + 4U > DDR3_BASE + DDR3_SIZE) {
        return;
    }
    uint32_t off = addr - DDR3_BASE;
    uint32_t data = (uint32_t)data_i;
    uint32_t strb = (uint32_t)wstrb_i;
    if (strb & 0x1U) g_ddr[off + 0] = (uint8_t)(data & 0xFFU);
    if (strb & 0x2U) g_ddr[off + 1] = (uint8_t)((data >> 8) & 0xFFU);
    if (strb & 0x4U) g_ddr[off + 2] = (uint8_t)((data >> 16) & 0xFFU);
    if (strb & 0x8U) g_ddr[off + 3] = (uint8_t)((data >> 24) & 0xFFU);
}
