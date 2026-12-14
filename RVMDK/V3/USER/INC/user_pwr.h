#ifndef __USER_PWR_H
#define __USER_PWR_H

#include "stm32f10x.h"

/*
 * Sleep key on PA1.
 *   PA1  -> key -> 3.3V, internal pull-down, pressed = high level.
 *   Press once  -> wait for release -> enter STOP mode.
 *   Press again -> EXTI1 rising edge wakes the MCU.
 */
void PWR_KeyInit(void);

/* Debounced key state: 1 = pressed (high level), 0 = released. */
uint8_t PWR_KeyPressed(void);

/* Block until the key is released, then drop any edge captured meanwhile. */
void PWR_WaitKeyRelease(void);

/* Returns 1 once if the MCU was woken by the key, then clears the flag. */
uint8_t PWR_WasWoken(void);

/*
 * Enter STOP mode (low-power regulator, WFI).
 * PA1 rising edge is the wake-up source.
 * The system clock is restored to 72MHz before this function returns.
 */
void PWR_EnterStop(void);

#endif
