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

#define RTC_RAW_REG_COUNT   7u                  /* seconds .. year (0x00 - 0x06) */
#define RTC_STOP_BIT        0x80u               /* reg 0x00, bit 7               */
#define RTC_OF_BIT          0x80u               /* reg 0x01, bit 7               */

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

/* TRUE if both nibbles are valid BCD digits (0-9) */
static boolean bcd_ok(uint8 v)
{
    return (((v & 0x0Fu) <= 9u) && ((v >> 4) <= 9u)) ? TRUE : FALSE;
}

/* Raw register check: all time/date fields must be valid BCD (control bits masked out).
 * Without this, garbage like 0x0F would decode to "15" and be accepted as a valid value. */
static boolean raw_regs_bcd_ok(const uint8 *r)
{
    return (bcd_ok(r[0] & 0x7Fu) &&             /* seconds      (bit7 = STOP)           */
            bcd_ok(r[1] & 0x7Fu) &&             /* minutes      (bit7 = OF)             */
            bcd_ok(r[2] & 0x3Fu) &&             /* hours        (bit7/6 = CENT_EN/CENT) */
            bcd_ok(r[3] & 0x07u) &&             /* day of week                          */
            bcd_ok(r[4] & 0x3Fu) &&             /* day                                  */
            bcd_ok(r[5] & 0x1Fu) &&             /* month                                */
            bcd_ok(r[6])) ? TRUE : FALSE;       /* year                                 */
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

/* Read STOP/OF flags directly from the chip. Returns FALSE on I2C error. */
static boolean read_run_flags(boolean *running)
{
    uint8 raw[2] = {0, 0};

    if (rtc3_generic_read(&g_rtc3, RTC3_REG_TIME_SEC, raw, 2) != RTC3_OK)
    {
        return FALSE;
    }
    *running = (((raw[0] & RTC_STOP_BIT) == 0) && ((raw[1] & RTC_OF_BIT) == 0)) ? TRUE : FALSE;
    return TRUE;
}

boolean rtc_init(void)
{
    uint8 raw[RTC_RAW_REG_COUNT] = {0, 0, 0, 0, 0, 0, 0};

    if (rtc3_init(&g_rtc3) != RTC3_OK)
    {
        return FALSE;
    }

    if (rtc3_generic_read(&g_rtc3, RTC3_REG_TIME_SEC, raw, RTC_RAW_REG_COUNT) != RTC3_OK)
    {
        return FALSE;
    }

    /* valid only if STOP (bit7 @0x00) and OF (bit7 @0x01) are both 0 ... */
    g_rtcValid = (((raw[0] & RTC_STOP_BIT) == 0) && ((raw[1] & RTC_OF_BIT) == 0)) ? TRUE : FALSE;

    /* ... and all fields are valid BCD (random content after loss of backup supply) */
    if (!raw_regs_bcd_ok(raw))
    {
        g_rtcValid = FALSE;
    }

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

/* TRUE = oscillator running (STOP = 0, OF = 0). If not running, time is marked as not valid. */
boolean rtc_is_running(void)
{
    boolean running = FALSE;

    if (!read_run_flags(&running) || !running)
    {
        g_rtcValid = FALSE;
        return FALSE;
    }
    return TRUE;
}

boolean rtc_set_time(uint8 hours, uint8 minutes, uint8 seconds)
{
    boolean ok;

    if ((hours > 23) || (minutes > 59) || (seconds > 59))
    {
        return FALSE;
    }

    g_rtc3.time.time_hours   = hours;
    g_rtc3.time.time_minutes = minutes;
    g_rtc3.time.time_seconds = seconds;

    ok = (rtc3_set_counting(&g_rtc3, 0) == RTC3_OK) &&          /* stop counting           */
         (rtc3_set_time(&g_rtc3) == RTC3_OK) &&                 /* also clears STOP and OF */
         (rtc3_set_counting(&g_rtc3, 1) == RTC3_OK);            /* start counting          */

    if (ok)
    {
        g_rtcValid = TRUE;
    }
    return ok;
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
    char    buf[UART_TX_MSG_MAX_LEN];
    boolean running = FALSE;

    if ((rtc3_get_time(&g_rtc3) != RTC3_OK) || !read_run_flags(&running))
    {
        uart_send_string("RTC: I2C error\r\n");
        return;
    }
    if (!running)
    {
        /* rtc3_get_time() masks STOP/OF - without this check a frozen time would look valid */
        g_rtcValid = FALSE;
        uart_send_string("RTC: oscillator stopped, use set_time=HH:MM:SS\r\n");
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
    uint8 r[RTC_RAW_REG_COUNT] = {0, 0, 0, 0, 0, 0, 0};
    char  buf[UART_TX_MSG_MAX_LEN];

    if (rtc3_generic_read(&g_rtc3, RTC3_REG_TIME_SEC, r, RTC_RAW_REG_COUNT) != RTC3_OK)
    {
        uart_send_string("RTC: I2C error\r\n");
        return;
    }
    (void)snprintf(buf, sizeof(buf), "REG00-06: %02X %02X %02X %02X %02X %02X %02X\r\n",
                   (unsigned)r[0], (unsigned)r[1], (unsigned)r[2], (unsigned)r[3],
                   (unsigned)r[4], (unsigned)r[5], (unsigned)r[6]);
    uart_send_string(buf);
}
