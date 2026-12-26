/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   opentx - https://github.com/opentx/opentx
 *   th9x - http://code.google.com/p/th9x
 *   er9x - http://code.google.com/p/er9x
 *   gruvin9x - http://code.google.com/p/gruvin9x
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "timers_driver.h"
#include "stm32_timer.h"
#include "stm32_hal_ll.h"

#include "hal.h"
#include "hal/watchdog_driver.h"

static volatile uint32_t _ms_ticks;
static volatile tmr10ms_t _10ms_ticks;

static void _init_1ms_timer()
{
  stm32_timer_enable_clock(MS_TIMER);
  if ((MS_TIMER->CR1 & TIM_CR1_CEN) == TIM_CR1_CEN) return;

  _ms_ticks = 0;
  MS_TIMER->ARR = 999; // 1mS in uS
  MS_TIMER->PSC = (PERI1_FREQUENCY * TIMER_MULT_APB1) / 1000000 - 1;  // 1uS
  MS_TIMER->CCER = 0;
  MS_TIMER->CCMR1 = 0;
  MS_TIMER->EGR = 0;
  MS_TIMER->CR1 = TIM_CR1_CEN | TIM_CR1_URS;
  MS_TIMER->DIER = TIM_DIER_UIE;

  NVIC_EnableIRQ(MS_TIMER_IRQn);
  NVIC_SetPriority(MS_TIMER_IRQn, 0);
}

void timersInit()
{
  _init_1ms_timer();
}

uint32_t timersGetMsTick()
{
  return _ms_ticks;
}

tmr10ms_t timersGet10msTick()
{
  return _10ms_ticks;
}

uint32_t timersGetUsTick()
{
  uint32_t ms;
  uint32_t us;

  do {
    ms = _ms_ticks;
    us = MS_TIMER->CNT;
    asm volatile("nop");
    asm volatile("nop");
  } while (ms != _ms_ticks);
  
  return ms * 1000 + us;
}

// FreeRTOS run-time stats clock
extern "C" uint32_t timersGetRunTimeCounter() { return timersGetUsTick(); }

static volatile uint32_t watchdogTimeout = 0;

void watchdogSuspend(uint32_t timeout)
{
  watchdogTimeout = timeout;
}

static inline void _interrupt_1ms()
{
  static uint8_t pre_scale = 0;

  ++pre_scale;
  ++_ms_ticks;

  __DSB();
  __ISB();

  // 5ms loop
  if(pre_scale == 5 || pre_scale == 10) {
    per5ms();
  }
  
  // 10ms loop
  if (pre_scale == 10) {
    pre_scale = 0;
    ++_10ms_ticks;

    if (watchdogTimeout) {
      watchdogTimeout -= 1;
      WDG_RESET();  // Retrigger hardware watchdog
    }
  }
}

static volatile bool adcTimeoutPending = false;

bool timersStartAdcTimeout(uint32_t us)
{
  // The mixer IRQ relays the timeout at a FreeRTOS-safe priority. Before
  // it is enabled the ADC driver uses its startup polling path.
  if (!(MIXER_SCHEDULER_TIMER->CR1 & TIM_CR1_CEN)) return false;

  // Program the compare and discard any stale match without being
  // preempted between reading CNT and clearing CC1IF.
  auto mask = __get_PRIMASK();
  __disable_irq();
  uint32_t match = MS_TIMER->CNT + us;
  MS_TIMER->CCR1 = match >= 1000 ? match - 1000 : match;
  MS_TIMER->SR = ~TIM_SR_CC1IF;
  MS_TIMER->DIER |= TIM_DIER_CC1IE;
  __set_PRIMASK(mask);
  return true;
}

void timersCancelAdcTimeout()
{
  MS_TIMER->DIER &= ~TIM_DIER_CC1IE;
  adcTimeoutPending = false;
}

bool timersTakeAdcTimeout()
{
  if (!adcTimeoutPending) return false;
  adcTimeoutPending = false;
  return true;
}

extern "C" void MS_TIMER_IRQHandler()
{
  // Clear only the flags we handle. A compare at CNT=0 can coincide with
  // the update, and a compare alone must never advance the system clock.
  auto status = MS_TIMER->SR;
  if ((status & TIM_SR_CC1IF) && (MS_TIMER->DIER & TIM_DIER_CC1IE)) {
    MS_TIMER->DIER &= ~TIM_DIER_CC1IE;
    MS_TIMER->SR = ~TIM_SR_CC1IF;
    adcTimeoutPending = true;
    NVIC_SetPendingIRQ(MIXER_SCHEDULER_TIMER_IRQn);
  }
  if (status & TIM_SR_UIF) {
    MS_TIMER->SR = ~TIM_SR_UIF;
    _interrupt_1ms();
  }
}
