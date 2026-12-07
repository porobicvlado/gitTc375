/**********************************************************************************************************************
 * \file App_Rtc.c
 * Thin application layer on top of the rtc3 driver.
 *********************************************************************************************************************/
#include <stdio.h>

#include "App_Rtc.h"
#include "rtc3.h"
#include "FreeRTOS.h"
#include "task.h"
#include "App_UartTasks.h"

static rtc3_t  g_rtc3;
static boolean g_rtcValid = FALSE;

static boolean is_leap(uint16 y)
{
    return (((y % 4) == 0) && ((y % 100) != 0)) || ((y % 400) == 0);
}

static uint8 days_in_month(uint8 m, uint16 y)
{
    static const uint8 d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return ((m == 2) && is_leap(y)) ? 29 : d[m - 1];
}

/* Sakamoto's algorithm: 1=Monday ... 7=Sunday (the driver does not calculate the day of the week) */
static uint8 calc_dow(uint8 d, uint8 m, uint16 y)
{
    static const uint8 t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    uint8 w;

    if (m < 3)
    {
        y -= 1;
    }
    w = (uint8)((y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7);    /* 0 = Sunday */
    return (w == 0) ? 7 : w;
}

/* Range checks on already decoded (BCD -> decimal) values */
static boolean time_fields_ok(const rtc3_t *c)
{
    return ((c->time.time_hours < 24) &&
            (c->time.time_minutes < 60) &&
            (c->time.time_seconds < 60)) ? TRUE : FALSE;
}

static boolean date_fields_ok(const rtc3_t *c)
{
    if ((c->date.day_of_the_week < 1) || (c->date.day_of_the_week > 7) ||
        (c->date.date_month < 1)      || (c->date.date_month > 12)     ||
        (c->date.date_year > 99)      || (c->date.date_day < 1))
    {
        return FALSE;
    }
    return (c->date.date_day <= days_in_month(c->date.date_month,
                                              (uint16)(2000u + c->date.date_year))) ? TRUE : FALSE;
}

boolean rtc_init(void)
{
    uint8 raw[2] = {0, 0};

    if (rtc3_init(&g_rtc3) != RTC3_OK)
    {
        return FALSE;
    }

    /* valid only if STOP (bit7 @0x00) and OF (bit7 @0x01) are both 0 */
    if (rtc3_generic_read(&g_rtc3, RTC3_REG_TIME_SEC, raw, 2) != RTC3_OK)
    {
        return FALSE;
    }
    g_rtcValid = (((raw[0] & 0x80) == 0) && ((raw[1] & 0x80) == 0)) ? TRUE : FALSE;

    /* time and date must also be in range, otherwise they are treated as not set */
    if ((rtc3_get_time(&g_rtc3) != RTC3_OK) || (rtc3_get_date(&g_rtc3) != RTC3_OK))
    {
        return FALSE;
    }
    if (!time_fields_ok(&g_rtc3) || !date_fields_ok(&g_rtc3))
    {
        g_rtcValid = FALSE;
    }
    return TRUE;
}

boolean rtc_time_valid(void)
{
    return g_rtcValid;
}

void rtc_set_time(uint8 hours, uint8 minutes, uint8 seconds)
{
    if ((hours > 23) || (minutes > 59) || (seconds > 59))
    {
        return;
    }

    rtc3_set_counting(&g_rtc3, 0);                      /* stop counting  */

    g_rtc3.time.time_hours   = hours;
    g_rtc3.time.time_minutes = minutes;
    g_rtc3.time.time_seconds = seconds;
    if (rtc3_set_time(&g_rtc3) == RTC3_OK)
    {
        g_rtcValid = TRUE;
    }

    rtc3_set_counting(&g_rtc3, 1);                      /* start counting */
}

boolean rtc_set_date(uint8 date, uint8 month, uint16 year)
{
    if ((year < 2000) || (year > 2099))                         { return FALSE; }
    if ((month < 1) || (month > 12))                            { return FALSE; }
    if ((date < 1) || (date > days_in_month(month, year)))      { return FALSE; }

    g_rtc3.date.day_of_the_week = calc_dow(date, month, year);
    g_rtc3.date.date_day        = date;
    g_rtc3.date.date_month      = month;
    g_rtc3.date.date_year       = (uint8)(year - 2000);

    return (rtc3_set_date(&g_rtc3) == RTC3_OK) ? TRUE : FALSE;
}

/* Each printout is assembled in a local buffer and sent as ONE message
 * (so it does not get interleaved with output from other tasks) */
void rtc_print_time(void)
{
    char buf[UART_TX_MSG_MAX_LEN];

    if (rtc3_get_time(&g_rtc3) != RTC3_OK)
    {
        uart_send_string("RTC: I2C error\r\n");
        return;
    }
    if (!time_fields_ok(&g_rtc3))
    {
        uart_send_string("RTC: invalid time, use set_time=HH:MM:SS\r\n");
        return;
    }

    (void)snprintf(buf, sizeof(buf), "TIME: %02u:%02u:%02u\r\n%s",
                   (unsigned)g_rtc3.time.time_hours,
                   (unsigned)g_rtc3.time.time_minutes,
                   (unsigned)g_rtc3.time.time_seconds,
                   g_rtcValid ? "" : "WARNING: time not set\r\n");
    uart_send_string(buf);
}

void rtc_print_date(void)
{
    static const char *const dayName[8] = {"?", "Monday", "Tuesday", "Wednesday",
                                           "Thursday", "Friday", "Saturday", "Sunday"};
    char buf[UART_TX_MSG_MAX_LEN];

    if (rtc3_get_date(&g_rtc3) != RTC3_OK)
    {
        uart_send_string("RTC: I2C error\r\n");
        return;
    }
    if (!date_fields_ok(&g_rtc3))
    {
        uart_send_string("RTC: invalid date, use set_date=DD.MM.YYYY\r\n");
        return;
    }

    (void)snprintf(buf, sizeof(buf), "DATE: %02u.%02u.20%02u %s\r\n%s",
                   (unsigned)g_rtc3.date.date_day,
                   (unsigned)g_rtc3.date.date_month,
                   (unsigned)g_rtc3.date.date_year,
                   dayName[g_rtc3.date.day_of_the_week],
                   g_rtcValid ? "" : "WARNING: date not set\r\n");
    uart_send_string(buf);
}

/* Diagnostics: raw registers 0x00..0x06 in hexadecimal */
void rtc_print_regs(void)
{
    uint8 r[7] = {0, 0, 0, 0, 0, 0, 0};
    char  buf[UART_TX_MSG_MAX_LEN];

    if (rtc3_generic_read(&g_rtc3, RTC3_REG_TIME_SEC, r, 7) != RTC3_OK)
    {
        uart_send_string("RTC: I2C error\r\n");
        return;
    }
    (void)snprintf(buf, sizeof(buf), "REG00-06: %02X %02X %02X %02X %02X %02X %02X\r\n",
                   (unsigned)r[0], (unsigned)r[1], (unsigned)r[2], (unsigned)r[3],
                   (unsigned)r[4], (unsigned)r[5], (unsigned)r[6]);
    uart_send_string(buf);
}
