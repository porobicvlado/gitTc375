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
 * \brief RTC 3 Click driver (BQ32000), adapted for Infineon AURIX (iLLD IfxI2c_I2c) + FreeRTOS.
 *        Derived from the MikroE rtc3 driver: MikroSDK HAL calls replaced with iLLD calls.
 */

#ifndef RTC3_H
#define RTC3_H

#include <stdint.h>
#include "I2c/I2c/IfxI2c_I2c.h"

/* Slave address (7-bit) */
#define RTC3_I2C_ADDRESS                    0x68

/* Register address */
#define RTC3_REG_TIME_SEC                   0x00
#define RTC3_REG_TIME_MIN                   0x01
#define RTC3_REG_TIME_HOUR                  0x02
#define RTC3_REG_TIME_DAY_OF_THE_WEEK       0x03
#define RTC3_REG_TIME_DATE_DAY              0x04
#define RTC3_REG_TIME_DATE_MONTH            0x05
#define RTC3_REG_TIME_DATE_YEAR             0x06
#define RTC3_REG_CONFIG1                    0x07
#define RTC3_REG_TRICKLE_CHARGE2            0x08
#define RTC3_REG_CONFIG2                    0x09
#define RTC3_REG_SF_KEY1                    0x20
#define RTC3_REG_SF_KEY2                    0x21
#define RTC3_REG_SFR                        0x22

/* Configuration bits */
#define RTC3_ENABLE_COUNTING                0x7F
#define RTC3_DISABLE_COUNTING               0x80
#define RTC3_CONFIG1_INITIAL                0x80
#define RTC3_TCH2_OPEN                      0x00
#define RTC3_TCH2_CLOSED                    0x20
#define RTC3_TCFE_OPEN                      0x00
#define RTC3_TCFE_CLOSED                    0x20
#define RTC3_FTF_NORMAL_512_HZ              0x00
#define RTC3_FTF_1_HZ                       0x01

/* Error code */
#define RTC3_OK                             0
#define RTC3_ERROR                          (-1)

/* Date data structure */
typedef struct
{
    uint8_t day_of_the_week;    /* 1-7  */
    uint8_t date_day;           /* 1-31 */
    uint8_t date_month;         /* 1-12 */
    uint8_t date_year;          /* 0-99 (20xx) */

} date_data_t;

/* Time data structure */
typedef struct
{
    uint8_t time_hours;         /* 0-23 */
    uint8_t time_minutes;       /* 0-59 */
    uint8_t time_seconds;       /* 0-59 */

} time_data_t;

/* Click ctx object */
typedef struct
{
    IfxI2c_I2c_Device i2c_dev;  /* I2C slave device handle (BQ32000, 0x68) - initialized in rtc3_init() */
    date_data_t       date;
    time_data_t       time;

} rtc3_t;

#ifdef __cplusplus
extern "C"{
#endif

/**
 * Calls init_I2C_module() (I2C master), creates the slave handle for 0x68 in ctx->i2c_dev and the mutex,
 * checks that the chip responds. Must be called from task context (scheduler running).
 */
int8_t rtc3_init ( rtc3_t *ctx );

/** Write len bytes starting at register reg (len <= 7), using ctx->i2c_dev. */
int8_t rtc3_generic_write ( rtc3_t *ctx, uint8_t reg, uint8_t *data_buf, uint8_t len );

/** Read len bytes starting at register reg, using ctx->i2c_dev. */
int8_t rtc3_generic_read ( rtc3_t *ctx, uint8_t reg, uint8_t *data_buf, uint8_t len );

/** Enable/Disable counting: 1 = start (STOP bit = 0), 0 = stop (STOP bit = 1). */
int8_t rtc3_set_counting ( rtc3_t *ctx, uint8_t en_dis );

/** Write ctx->time (hours, minutes, seconds). Clears the STOP and OF flags. */
int8_t rtc3_set_time ( rtc3_t *ctx );

/** Read time into ctx->time (STOP/OF/CENT bits are masked out). */
int8_t rtc3_get_time ( rtc3_t *ctx );

/** Write ctx->date (day of the week, day, month, year). */
int8_t rtc3_set_date ( rtc3_t *ctx );

/** Read date into ctx->date. */
int8_t rtc3_get_date ( rtc3_t *ctx );

/** Calibration: cal_sign 0 = positive (n/491520 ppm), 1 = negative (n/245760 ppm). */
int8_t rtc3_set_calibration ( rtc3_t *ctx, uint8_t cal_sign, uint8_t cal_number );

/** Trickle charger TCH2 bit: 0 = open, 1 = closed. */
int8_t rtc3_set_trickle_charge ( rtc3_t *ctx, uint8_t tch2 );

/** TCFE bit (trickle charge FET): 0 = open, 1 = closed. */
int8_t rtc3_set_trickle_charge_bypass ( rtc3_t *ctx, uint8_t tcfe );

/** Special function key 1 / 2 (the key is 0x5E). */
int8_t rtc3_set_special_function_key1 ( rtc3_t *ctx, uint8_t sfkey1 );
int8_t rtc3_set_special_function_key2 ( rtc3_t *ctx, uint8_t sfkey2 );

/** Calibration output frequency: 0 = 512 Hz, 1 = 1 Hz. */
int8_t rtc3_set_frequency_calibration ( rtc3_t *ctx, uint8_t ftf );

#ifdef __cplusplus
}
#endif
#endif  /* RTC3_H */
