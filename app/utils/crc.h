#ifndef __CRC_H__
#define __CRC_H__

#include <stdint.h>
#include <stddef.h>

uint8_t crc8_calc(const void *data, size_t length);

uint16_t crc16_calc(const void *data, size_t length);

uint32_t crc32_calc(uint32_t crc, const void *src, size_t size);

void ky_crc_init(uint16_t* crc);
void ky_crc_accumulate_buf(uint16_t* crc, const uint8_t* buf, uint16_t len);
void ky_crc_accumulate(uint16_t* crc, uint8_t data);
uint16_t ky_crc_calculate(const uint8_t* buf, uint16_t len);

/**
 * CRC-16/CCITT-FALSE
 * poly=0x1021, init=0xFFFF, no reflect-in, no reflect-out, xor-out=0x0000
 * Test vectors: "" -> 0xFFFF, "123456789" -> 0x29B1
 */
uint16_t crc16_ccitt_false(const uint8_t *data, size_t len);
#endif
