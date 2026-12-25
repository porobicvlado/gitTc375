/**********************************************************************************************************************
 * \file App_Rtc.h
 * Application layer on top of the rtc3 driver (BQ32000)
 *********************************************************************************************************************/
#ifndef APP_RTC_H_
#define APP_RTC_H_

#include "Ifx_Types.h"

/* Call from task context (the scheduler must be running: rtc3 uses a mutex and vTaskDelay) */
boolean rtc_init(void);                                         /* TRUE = chip responds on I2C                      */
boolean rtc_time_valid(void);                                   /* FALSE = STOP/OF set, invalid BCD or out of range */
boolean rtc_is_running(void);                                   /* TRUE = STOP = 0 and OF = 0 (oscillator running)  */
boolean rtc_set_time(uint8 hours, uint8 minutes, uint8 seconds);/* FALSE = invalid input or I2C error               */
boolean rtc_set_date(uint8 date, uint8 month, uint16 year);     /* 2000-2099, day of the week is calculated         */

/* Print to UART (PC) for the get_time / get_date commands */
void    rtc_print_time(void);
void    rtc_print_date(void);
void    rtc_print_regs(void);                                   /* diagnostics: raw registers 0x00-0x06             */

#endif /* APP_RTC_H_ */
