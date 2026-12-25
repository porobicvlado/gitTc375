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
 * \file
 *
 * RTC 3 Click driver (BQ32000), adapted for Infineon AURIX (iLLD IfxI2c_I2c) + FreeRTOS.
 * The I2C master is brought up in init_I2C_module() (I2C_Read_Ext_Device.c, unchanged);
 * this file only creates the slave handle for the BQ32000 (stored in ctx->i2c_dev) on the same master handle.
 */

#include "rtc3.h"
#include "Ifx_Types.h"
#include "I2c/I2c/IfxI2c_I2c.h"
#include "I2C_Read_Ext_Device.h"        /* init_I2C_module() */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#define RTC3_I2C_TIMEOUT        pdMS_TO_TICKS(20)   /* max time spent retrying on NAK      */
#define RTC3_MUTEX_TIMEOUT      pdMS_TO_TICKS(50)   /* max wait for a busy bus             */
#define RTC3_MAX_WRITE_LEN      7                   /* seconds..year = 7 registers         */

/* Defined in I2C_Read_Ext_Device.c (its header has no extern declaration) */
extern IfxI2c_I2c g_i2cHandle;

static SemaphoreHandle_t g_rtc3Mutex = NULL;        /* protects the shared I2C bus         */

/* ------------------------------------------------------------- BCD helpers */

static uint8_t dec_to_bcd ( uint8_t v )
{
    return ( uint8_t )( ( ( v / 10 ) << 4 ) | ( v % 10 ) );
}

static uint8_t bcd_to_dec ( uint8_t v )
{
    return ( uint8_t )( ( ( v >> 4 ) * 10 ) + ( v & 0x0F ) );
}

/* ------------------------------------------------- I2C (Infineon example) */

/* NAK retry loop from the Infineon example, but with a timeout and vTaskDelay(pdMS_TO_TICKS(1))
 * instead of an endless busy-wait */
static boolean poll_write ( IfxI2c_I2c_Device *dev, uint8 *buf, Ifx_SizeT len )
{
    TickType_t        start = xTaskGetTickCount( );
    IfxI2c_I2c_Status st;

    while ( ( st = IfxI2c_I2c_write( dev, buf, len ) ) == IfxI2c_I2c_Status_nak )
    {
        if ( ( xTaskGetTickCount( ) - start ) > RTC3_I2C_TIMEOUT )
        {
            return FALSE;
        }
        vTaskDelay( pdMS_TO_TICKS( 1 ) );
    }
    return ( st == IfxI2c_I2c_Status_ok ) ? TRUE : FALSE;
}

static boolean poll_read ( IfxI2c_I2c_Device *dev, uint8 *buf, Ifx_SizeT len )
{
    TickType_t        start = xTaskGetTickCount( );
    IfxI2c_I2c_Status st;

    while ( ( st = IfxI2c_I2c_read( dev, buf, len ) ) == IfxI2c_I2c_Status_nak )
    {
        if ( ( xTaskGetTickCount( ) - start ) > RTC3_I2C_TIMEOUT )
        {
            return FALSE;
        }
        vTaskDelay( pdMS_TO_TICKS( 1 ) );
    }
    return ( st == IfxI2c_I2c_Status_ok ) ? TRUE : FALSE;
}

/* ------------------------------------------------ PUBLIC FUNCTION DEFINITIONS */

int8_t rtc3_init ( rtc3_t *ctx )
{
    uint8_t probe = 0;

    if ( ctx == NULL )
    {
        return RTC3_ERROR;
    }

    /* 1) Infineon: I2C0 master (P13.1/P13.2, 400 kHz) - code from the example, unchanged */
    init_I2C_module( );

    /* 2) Slave handle for the BQ32000 on the same master handle */
    IfxI2c_I2c_deviceConfig i2cDeviceConfig;
    IfxI2c_I2c_initDeviceConfig( &i2cDeviceConfig, &g_i2cHandle );
    i2cDeviceConfig.deviceAddress = RTC3_I2C_ADDRESS << 1;      /* 7-bit address, bit 0 is R/W */
    IfxI2c_I2c_initDevice( &ctx->i2c_dev, &i2cDeviceConfig );

    if ( g_rtc3Mutex == NULL )
    {
        g_rtc3Mutex = xSemaphoreCreateMutex( );
        if ( g_rtc3Mutex == NULL )
        {
            return RTC3_ERROR;
        }
    }

    ctx->time.time_hours = 0;
    ctx->time.time_minutes = 0;
    ctx->time.time_seconds = 0;
    ctx->date.day_of_the_week = 1;
    ctx->date.date_day = 1;
    ctx->date.date_month = 1;
    ctx->date.date_year = 0;

    return rtc3_generic_read( ctx, RTC3_REG_TIME_SEC, &probe, 1 );
}

int8_t rtc3_generic_write ( rtc3_t *ctx, uint8_t reg, uint8_t *data_buf, uint8_t len )
{
    uint8_t tx_buf[ RTC3_MAX_WRITE_LEN + 1 ];
    uint8_t cnt;
    boolean ok = FALSE;

    if ( ( ctx == NULL ) || ( len > RTC3_MAX_WRITE_LEN ) )
    {
        return RTC3_ERROR;
    }

    tx_buf[ 0 ] = reg;
    for ( cnt = 0; cnt < len; cnt++ )
    {
        tx_buf[ cnt + 1 ] = data_buf[ cnt ];
    }

    if ( ( g_rtc3Mutex != NULL ) && ( xSemaphoreTake( g_rtc3Mutex, RTC3_MUTEX_TIMEOUT ) == pdTRUE ) )
    {
        ok = poll_write( &ctx->i2c_dev, tx_buf, ( Ifx_SizeT )( len + 1 ) );
        xSemaphoreGive( g_rtc3Mutex );
    }

    return ok ? RTC3_OK : RTC3_ERROR;
}

int8_t rtc3_generic_read ( rtc3_t *ctx, uint8_t reg, uint8_t *data_buf, uint8_t len )
{
    boolean ok = FALSE;

    if ( ctx == NULL )
    {
        return RTC3_ERROR;
    }

    if ( ( g_rtc3Mutex != NULL ) && ( xSemaphoreTake( g_rtc3Mutex, RTC3_MUTEX_TIMEOUT ) == pdTRUE ) )
    {
        /* write(register address) then read(len), as in the Infineon example */
        ok = poll_write( &ctx->i2c_dev, &reg, 1 ) && poll_read( &ctx->i2c_dev, data_buf, ( Ifx_SizeT )len );
        xSemaphoreGive( g_rtc3Mutex );
    }

    return ok ? RTC3_OK : RTC3_ERROR;
}

int8_t rtc3_set_counting ( rtc3_t *ctx, uint8_t en_dis )
{
    uint8_t temp_w = 0;

    if ( RTC3_OK != rtc3_generic_read( ctx, RTC3_REG_TIME_SEC, &temp_w, 1 ) )
    {
        return RTC3_ERROR;
    }

    if ( 1 == en_dis )
    {
        temp_w &= ( uint8_t )~0x80;
    }
    else if ( 0 == en_dis )
    {
        temp_w |= 0x80;
    }
    else
    {
        return RTC3_ERROR;
    }

    return rtc3_generic_write( ctx, RTC3_REG_TIME_SEC, &temp_w, 1 );
}

int8_t rtc3_set_time ( rtc3_t *ctx )
{
    uint8_t data_buf[ 3 ] = { 0 };

    data_buf[ 0 ] = dec_to_bcd( ctx->time.time_seconds );
    data_buf[ 1 ] = dec_to_bcd( ctx->time.time_minutes );
    data_buf[ 2 ] = dec_to_bcd( ctx->time.time_hours );

    return rtc3_generic_write( ctx, RTC3_REG_TIME_SEC, data_buf, 3 );
}

int8_t rtc3_get_time ( rtc3_t *ctx )
{
    uint8_t data_buf[ 3 ] = { 0 };

    if ( RTC3_OK != rtc3_generic_read( ctx, RTC3_REG_TIME_SEC, data_buf, 3 ) )
    {
        return RTC3_ERROR;
    }

    ctx->time.time_seconds = bcd_to_dec( data_buf[ 0 ] & 0x7F );    /* bit7 = STOP           */
    ctx->time.time_minutes = bcd_to_dec( data_buf[ 1 ] & 0x7F );    /* bit7 = OF             */
    ctx->time.time_hours   = bcd_to_dec( data_buf[ 2 ] & 0x3F );    /* bit7/6 = CENT_EN/CENT */

    return RTC3_OK;
}

int8_t rtc3_set_date ( rtc3_t *ctx )
{
    uint8_t data_buf[ 4 ] = { 0 };

    data_buf[ 0 ] = dec_to_bcd( ctx->date.day_of_the_week );
    data_buf[ 1 ] = dec_to_bcd( ctx->date.date_day );
    data_buf[ 2 ] = dec_to_bcd( ctx->date.date_month );
    data_buf[ 3 ] = dec_to_bcd( ctx->date.date_year );

    return rtc3_generic_write( ctx, RTC3_REG_TIME_DAY_OF_THE_WEEK, data_buf, 4 );
}

int8_t rtc3_get_date ( rtc3_t *ctx )
{
    uint8_t data_buf[ 4 ] = { 0 };

    if ( RTC3_OK != rtc3_generic_read( ctx, RTC3_REG_TIME_DAY_OF_THE_WEEK, data_buf, 4 ) )
    {
        return RTC3_ERROR;
    }

    /* mask unused bits; range validity is checked in App_Rtc.c */
    ctx->date.day_of_the_week = bcd_to_dec( data_buf[ 0 ] & 0x07 );
    ctx->date.date_day        = bcd_to_dec( data_buf[ 1 ] & 0x3F );
    ctx->date.date_month      = bcd_to_dec( data_buf[ 2 ] & 0x1F );
    ctx->date.date_year       = bcd_to_dec( data_buf[ 3 ] );

    return RTC3_OK;
}

int8_t rtc3_set_calibration ( rtc3_t *ctx, uint8_t cal_sign, uint8_t cal_number )
{
    uint8_t temp = RTC3_CONFIG1_INITIAL;

    temp |= ( uint8_t )( cal_sign << 5 );
    temp |= cal_number;

    return rtc3_generic_write( ctx, RTC3_REG_CONFIG1, &temp, 1 );
}

int8_t rtc3_set_trickle_charge ( rtc3_t *ctx, uint8_t tch2 )
{
    uint8_t temp = 0;

    if ( RTC3_OK != rtc3_generic_read( ctx, RTC3_REG_TRICKLE_CHARGE2, &temp, 1 ) )
    {
        return RTC3_ERROR;
    }

    if ( 0 == tch2 )
    {
        temp &= ( uint8_t )~RTC3_TCH2_CLOSED;
    }
    else
    {
        temp |= RTC3_TCH2_CLOSED;
    }

    return rtc3_generic_write( ctx, RTC3_REG_TRICKLE_CHARGE2, &temp, 1 );
}

int8_t rtc3_set_trickle_charge_bypass ( rtc3_t *ctx, uint8_t tcfe )
{
    uint8_t temp = 0;

    if ( RTC3_OK != rtc3_generic_read( ctx, RTC3_REG_CONFIG2, &temp, 1 ) )
    {
        return RTC3_ERROR;
    }

    if ( 0 == tcfe )
    {
        temp &= ( uint8_t )~RTC3_TCFE_CLOSED;
    }
    else
    {
        temp |= RTC3_TCFE_CLOSED;
    }

    return rtc3_generic_write( ctx, RTC3_REG_CONFIG2, &temp, 1 );
}

int8_t rtc3_set_special_function_key1 ( rtc3_t *ctx, uint8_t sfkey1 )
{
    return rtc3_generic_write( ctx, RTC3_REG_SF_KEY1, &sfkey1, 1 );
}

int8_t rtc3_set_special_function_key2 ( rtc3_t *ctx, uint8_t sfkey2 )
{
    return rtc3_generic_write( ctx, RTC3_REG_SF_KEY2, &sfkey2, 1 );
}

int8_t rtc3_set_frequency_calibration ( rtc3_t *ctx, uint8_t ftf )
{
    uint8_t w_temp = ( 0 == ftf ) ? RTC3_FTF_NORMAL_512_HZ : RTC3_FTF_1_HZ;

    return rtc3_generic_write( ctx, RTC3_REG_SFR, &w_temp, 1 );
}

/* ------------------------------------------------------------------ END */
