/****************************************************************************
** Copyright (C) 2026 MikroElektronika d.o.o.
** Contact: https://www.mikroe.com/contact
**
** Permission is hereby granted, free of charge, to any person obtaining a copy
** of this software and associated documentation files (the "Software"), to deal
** in the Software without restriction, including without limitation the rights
** to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
** copies of the Software, and to permit persons to whom the Software is
** furnished to do so, subject to the following conditions:
** The above copyright notice and this permission notice shall be
** included in all copies or substantial portions of the Software.
**
** THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
** EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
** OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
** IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
** DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT
** OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
**  USE OR OTHER DEALINGS IN THE SOFTWARE.
****************************************************************************/

/*!
 * @file eeprom5.h
 * @brief This file contains API for EEPROM 5 Click Driver.
 *        Adapted for Infineon AURIX (iLLD QSPI via SPI_CPU.c) + FreeRTOS:
 *        MikroSDK HAL calls replaced with SPI_CPU.c / IfxPort calls.
 */

#ifndef EEPROM5_H
#define EEPROM5_H

#include <stdint.h>

/**
 * @brief EEPROM 5 commands.
 * @details Specified commands of EEPROM 5 Click driver.
 */
#define EEPROM5_CMD_WRSR                    0x01
#define EEPROM5_CMD_WRITE                   0x02
#define EEPROM5_CMD_READ                    0x03
#define EEPROM5_CMD_WRDI                    0x04
#define EEPROM5_CMD_RDSR                    0x05
#define EEPROM5_CMD_WREN                    0x06

/**
 * @brief EEPROM 5 memory organization.
 * @details Memory size, last address and page size (M95M02, verify in datasheet).
 */
#define EEPROM5_MEMORY_SIZE                 0x00040000ul
#define EEPROM5_MEMORY_ADDR_END             0x0003FFFFul
#define EEPROM5_PAGE_SIZE                   256

/**
 * @brief EEPROM 5 status register bits.
 * @details Write in progress and write enable latch bits.
 */
#define EEPROM5_SR_WIP                      0x01
#define EEPROM5_SR_WEL                      0x02

/**
 * @brief EEPROM 5 error codes.
 * @details Return values of the driver functions.
 */
#define EEPROM5_OK                          0
#define EEPROM5_ERROR                       (-1)

#ifdef __cplusplus
extern "C"{
#endif

/**
 * @brief EEPROM 5 initialization function.
 * @details Sets CS/HOLD/WP pins to inactive level, initializes the SPI master (initQSPI()),
 * creates the mutex and checks that the chip responds (WREN -> WEL set).
 * Must be called from task context (scheduler running).
 * @return @li @c  0 - Success,
 *         @li @c -1 - Error.
 */
int8_t eeprom5_init ( void );

/**
 * @brief EEPROM 5 read memory function.
 * @details Reads @b len bytes starting from @b addr (no page limit).
 * @param[in] addr : Start address (0x00000 - 0x3FFFF).
 * @param[out] data : Read data.
 * @param[in] len : Number of bytes to read.
 * @return @li @c  0 - Success,
 *         @li @c -1 - Error.
 */
int8_t eeprom5_read ( uint32_t addr, uint8_t *data, uint32_t len );

/**
 * @brief EEPROM 5 write memory function.
 * @details Writes @b len bytes starting from @b addr. The write is split on page boundaries,
 * WREN is sent before each page write and the end of each internal write cycle is awaited.
 * @param[in] addr : Start address (0x00000 - 0x3FFFF).
 * @param[in] data : Data to be written.
 * @param[in] len : Number of bytes to write.
 * @return @li @c  0 - Success,
 *         @li @c -1 - Error.
 */
int8_t eeprom5_write ( uint32_t addr, const uint8_t *data, uint32_t len );

/**
 * @brief EEPROM 5 get status function.
 * @details Reads the status register (bit0 = WIP, bit1 = WEL, bit3:2 = BP, bit7 = SRWD).
 * @param[out] status : Status register value.
 * @return @li @c  0 - Success,
 *         @li @c -1 - Error.
 */
int8_t eeprom5_read_status ( uint8_t *status );

#ifdef __cplusplus
}
#endif
#endif  /* EEPROM5_H */
