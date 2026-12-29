/* Stands in for ../hw.h, to run store.c and backup.c on a computer: see host.c */
#ifndef HW_H
#define HW_H
#include <stdint.h>
#define GAP_0
#define GAP_1
#define OUT_RATE 46875
#define BLOCK 64
extern volatile uint32_t hw_ms;
void wait_us(uint32_t us);
enum { SPI_6MHZ, SPI_3MHZ, SPI_1_5MHZ, SPI_SPEEDS };
void spi_speed(int speed);
void spi_select(int on);
void spi_transfer(const uint8_t *out, uint8_t *in, uint32_t n);
#define __DMB() ((void)0)
#define __disable_irq() ((void)0)
#define __enable_irq() ((void)0)
#define __CLZ(x) ((uint32_t)__builtin_clz(x))
#endif
