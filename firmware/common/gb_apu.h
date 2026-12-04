#ifndef ATAEGINA_GB_APU_H
#define ATAEGINA_GB_APU_H

#include <stdint.h>

void    gb_apu_reset(void);
uint8_t gb_apu_read(uint16_t addr);
void    gb_apu_write(uint16_t addr, uint8_t val);
void    gb_apu_pump(uint32_t max_samples);

#endif /* ATAEGINA_GB_APU_H */
