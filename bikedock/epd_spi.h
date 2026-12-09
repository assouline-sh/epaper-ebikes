#ifndef EPD_SPI_H_
#define EPD_SPI_H_

#include <Arduino.h>

//项目板子
#define SCK 12
#define MOSI 11
#define RES 10
#define DC 13
#define CS 14
#define BUSY 9

/* Pin set/clear. Changed from digitalWrite() to direct GPIO register writes,
   which is ~10x faster (all these pins are below 32). A few NOPs keep the
   clock comfortably within the panel's SPI speed limit. */
#include "soc/gpio_reg.h"
#define EPD_PIN_LOW(p)  REG_WRITE(GPIO_OUT_W1TC_REG, 1UL << (p))
#define EPD_PIN_HIGH(p) REG_WRITE(GPIO_OUT_W1TS_REG, 1UL << (p))
#define EPD_NOPS() __asm__ __volatile__("nop; nop; nop; nop; nop; nop; nop; nop;")

#define EPD_SCK_Clr() do { EPD_PIN_LOW(SCK); EPD_NOPS(); } while (0)
#define EPD_SCK_Set() do { EPD_PIN_HIGH(SCK); EPD_NOPS(); } while (0)

#define EPD_MOSI_Clr() EPD_PIN_LOW(MOSI)
#define EPD_MOSI_Set() EPD_PIN_HIGH(MOSI)

#define EPD_RES_Clr() digitalWrite(RES, LOW)
#define EPD_RES_Set() digitalWrite(RES, HIGH)

#define EPD_DC_Clr() EPD_PIN_LOW(DC)
#define EPD_DC_Set() EPD_PIN_HIGH(DC)

#define EPD_CS_Clr() do { EPD_PIN_LOW(CS); EPD_NOPS(); } while (0)
#define EPD_CS_Set() do { EPD_NOPS(); EPD_PIN_HIGH(CS); } while (0)

#define EPD_ReadBUSY digitalRead(BUSY)

/* 函数声明 */
void EPD_GPIOInit(void);
void EPD_WR_Bus(uint8_t dat);
void EPD_WR_REG(uint8_t reg);
void EPD_WR_DATA8(uint8_t dat);

#endif
