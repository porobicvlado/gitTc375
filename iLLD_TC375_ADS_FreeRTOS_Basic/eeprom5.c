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
 * @file eeprom5.c
 * @brief EEPROM 5 Click Driver.
 *
 * Adapted for Infineon AURIX (iLLD) + FreeRTOS.
 * The SPI master (QSPI2 on mikroBUS) is brought up in initQSPI() (SPI_CPU.c);
 * this file drives CS/HOLD/WP as GPIOs and implements the M95M02 protocol.
 */

#include <string.h>
#include "eeprom5.h"
#include "Ifx_Types.h"
#include "IfxPort.h"
#include "SPI_CPU.h"                    /* initQSPI(), transferData() */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

/**
 * @brief Dummy data.
 * @details Definition of dummy data.
 */
#define DUMMY  0x00

/* mikroBUS GPIO pins - TC375 lite Kit user manual, chapter 4.2, Figure 6 (all active low on the Click) */
#define EEPROM5_CS_PIN          &MODULE_P14, 7      /* mikroBUS 3  - CS               */
#define EEPROM5_HOLD_PIN        &MODULE_P10, 6      /* mikroBUS 2  - RST -> Click HLD */
#define EEPROM5_WP_PIN          &MODULE_P02, 8      /* mikroBUS 16 - PWM -> Click WP  */

#define EEPROM5_HDR_LEN         4                   /* instruction + 24-bit address           */
#define EEPROM5_MAX_DATA_XFER   64                  /* data bytes per SPI frame (stack buffer) */
#define EEPROM5_WRITE_TIMEOUT   pdMS_TO_TICKS(20)   /* > max internal write cycle tW          */
#define EEPROM5_MUTEX_TIMEOUT   pdMS_TO_TICKS(100)  /* max wait for a busy device             */

static SemaphoreHandle_t g_eeprom5Mutex = NULL;

/* --------------------------------------------------------------- SPI helpers */

/* One SPI frame: CS low for the whole buffer (instruction + address + data), then high */
static void eeprom5_xfer ( const uint8_t *tx_buf, uint8_t *rx_buf, uint16_t len )
{
    IfxPort_setPinLow( EEPROM5_CS_PIN );
    transferData( tx_buf, rx_buf, ( Ifx_SizeT )len );
    IfxPort_setPinHigh( EEPROM5_CS_PIN );
}

static void eeprom5_send_cmd ( uint8_t cmd )
{
    eeprom5_xfer( &cmd, NULL_PTR, 1 );
}

static uint8_t eeprom5_get_status_raw ( void )
{
    uint8_t tx_buf[ 2 ] = { EEPROM5_CMD_RDSR, DUMMY };
    uint8_t rx_buf[ 2 ] = { 0 };

    eeprom5_xfer( tx_buf, rx_buf, 2 );

    return rx_buf[ 1 ];
}

/* Poll WIP until the internal write cycle ends (vTaskDelay instead of a busy-wait) */
static boolean eeprom5_wait_write_done ( void )
{
    TickType_t start = xTaskGetTickCount( );

    while ( ( eeprom5_get_status_raw( ) & EEPROM5_SR_WIP ) != 0 )
    {
        if ( ( xTaskGetTickCount( ) - start ) > EEPROM5_WRITE_TIMEOUT )
        {
            return FALSE;
        }
        vTaskDelay( pdMS_TO_TICKS( 1 ) );
    }
    return TRUE;
}

static void eeprom5_fill_header ( uint8_t *tx_buf, uint8_t cmd, uint32_t addr )
{
    tx_buf[ 0 ] = cmd;
    tx_buf[ 1 ] = ( uint8_t ) ( addr >> 16 );
    tx_buf[ 2 ] = ( uint8_t ) ( addr >> 8 );
    tx_buf[ 3 ] = ( uint8_t ) addr;
}

/* ------------------------------------------------ PUBLIC FUNCTION DEFINITIONS */

int8_t eeprom5_init ( void )
{
    /* GPIO level is set before output mode, so the pins never glitch low.
     * CS inactive (high), HOLD inactive (high), WP inactive (high = writes allowed) */
    IfxPort_setPinHigh( EEPROM5_CS_PIN );
    IfxPort_setPinHigh( EEPROM5_HOLD_PIN );
    IfxPort_setPinHigh( EEPROM5_WP_PIN );
    IfxPort_setPinModeOutput( EEPROM5_CS_PIN, IfxPort_OutputMode_pushPull, IfxPort_OutputIdx_general );
    IfxPort_setPinModeOutput( EEPROM5_HOLD_PIN, IfxPort_OutputMode_pushPull, IfxPort_OutputIdx_general );
    IfxPort_setPinModeOutput( EEPROM5_WP_PIN, IfxPort_OutputMode_pushPull, IfxPort_OutputIdx_general );

    /* Infineon: QSPI2 master on mikroBUS (SPI_CPU.c) - same pattern as rtc3_init() -> init_I2C_module() */
    initQSPI( );

    if ( g_eeprom5Mutex == NULL )
    {
        g_eeprom5Mutex = xSemaphoreCreateMutex( );
        if ( g_eeprom5Mutex == NULL )
        {
            return EEPROM5_ERROR;
        }
    }

    /* Probe: WREN must set WEL in the status register, WRDI clears it again */
    eeprom5_send_cmd( EEPROM5_CMD_WREN );
    if ( ( eeprom5_get_status_raw( ) & EEPROM5_SR_WEL ) == 0 )
    {
        vSemaphoreDelete( g_eeprom5Mutex );
        g_eeprom5Mutex = NULL;          /* API calls return EEPROM5_ERROR */
        return EEPROM5_ERROR;           /* chip does not respond (wiring, pins, HOLD, SPI mode) */
    }
    eeprom5_send_cmd( EEPROM5_CMD_WRDI );

    return EEPROM5_OK;
}

int8_t eeprom5_read_status ( uint8_t *status )
{
    if ( ( g_eeprom5Mutex == NULL ) || ( status == NULL ) )
    {
        return EEPROM5_ERROR;
    }
    if ( xSemaphoreTake( g_eeprom5Mutex, EEPROM5_MUTEX_TIMEOUT ) != pdTRUE )
    {
        return EEPROM5_ERROR;
    }

    *status = eeprom5_get_status_raw( );

    xSemaphoreGive( g_eeprom5Mutex );
    return EEPROM5_OK;
}

int8_t eeprom5_read ( uint32_t addr, uint8_t *data, uint32_t len )
{
    uint8_t tx_buf[ EEPROM5_HDR_LEN + EEPROM5_MAX_DATA_XFER ];
    uint8_t rx_buf[ EEPROM5_HDR_LEN + EEPROM5_MAX_DATA_XFER ];

    if ( ( g_eeprom5Mutex == NULL ) || ( data == NULL ) || ( len == 0 ) ||
         ( addr > EEPROM5_MEMORY_ADDR_END ) || ( len > ( EEPROM5_MEMORY_SIZE - addr ) ) )
    {
        return EEPROM5_ERROR;
    }
    if ( xSemaphoreTake( g_eeprom5Mutex, EEPROM5_MUTEX_TIMEOUT ) != pdTRUE )
    {
        return EEPROM5_ERROR;
    }

    while ( len > 0 )
    {
        uint32_t chunk = ( len > EEPROM5_MAX_DATA_XFER ) ? EEPROM5_MAX_DATA_XFER : len;

        /* [READ][A23..A16][A15..A8][A7..A0][dummy...] -> data is clocked in during the dummy bytes */
        memset( tx_buf, DUMMY, sizeof( tx_buf ) );
        eeprom5_fill_header( tx_buf, EEPROM5_CMD_READ, addr );
        eeprom5_xfer( tx_buf, rx_buf, ( uint16_t )( EEPROM5_HDR_LEN + chunk ) );
        memcpy( data, &rx_buf[ EEPROM5_HDR_LEN ], chunk );

        addr += chunk;
        data += chunk;
        len  -= chunk;
    }

    xSemaphoreGive( g_eeprom5Mutex );
    return EEPROM5_OK;
}

int8_t eeprom5_write ( uint32_t addr, const uint8_t *data, uint32_t len )
{
    uint8_t tx_buf[ EEPROM5_HDR_LEN + EEPROM5_MAX_DATA_XFER ];
    boolean ok = TRUE;

    if ( ( g_eeprom5Mutex == NULL ) || ( data == NULL ) || ( len == 0 ) ||
         ( addr > EEPROM5_MEMORY_ADDR_END ) || ( len > ( EEPROM5_MEMORY_SIZE - addr ) ) )
    {
        return EEPROM5_ERROR;
    }
    if ( xSemaphoreTake( g_eeprom5Mutex, EEPROM5_MUTEX_TIMEOUT ) != pdTRUE )
    {
        return EEPROM5_ERROR;
    }

    while ( ( len > 0 ) && ok )
    {
        /* never cross a page boundary (the write would wrap to the start of the same page) */
        uint32_t chunk = EEPROM5_PAGE_SIZE - ( addr % EEPROM5_PAGE_SIZE );
        if ( chunk > EEPROM5_MAX_DATA_XFER ) { chunk = EEPROM5_MAX_DATA_XFER; }
        if ( chunk > len )                   { chunk = len; }

        /* WEL is cleared automatically after every write - WREN must precede each write */
        eeprom5_send_cmd( EEPROM5_CMD_WREN );

        eeprom5_fill_header( tx_buf, EEPROM5_CMD_WRITE, addr );
        memcpy( &tx_buf[ EEPROM5_HDR_LEN ], data, chunk );
        eeprom5_xfer( tx_buf, NULL_PTR, ( uint16_t )( EEPROM5_HDR_LEN + chunk ) );

        ok = eeprom5_wait_write_done( );

        addr += chunk;
        data += chunk;
        len  -= chunk;
    }

    xSemaphoreGive( g_eeprom5Mutex );
    return ok ? EEPROM5_OK : EEPROM5_ERROR;
}
// ------------------------------------------------------------------------- END
