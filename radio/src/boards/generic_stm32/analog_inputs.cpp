/*
 * Copyright (C) EdgeTx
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

#include "analog_inputs.h"
#include "stm32_adc.h"
#include "stm32_spi_adc.h"
#include "sticks_pwm_driver.h"
#include "flysky_gimbal_driver.h"

#include "hal.h"

#if defined(ADC_SPI)
  #include "ads79xx.h"
#endif

#if defined(SIXPOS_SWITCH_INDEX)
  #include "rgb_leds.h"
#endif

#include "definitions.h"

#include "myeeprom.h"
#include "translations/translations.h"

#include <string.h>

#if defined(FREE_RTOS) && !defined(BOOT)
  #define ADC_SLEEP
  #include "os/task.h"
  #include "timers_driver.h"
  #include <FreeRTOS/include/FreeRTOS.h>
  #include <FreeRTOS/include/semphr.h>
#endif

// generated files
#include "stm32_adc_inputs.inc"
#include "stm32_pwm_inputs.inc"
#include "hal_adc_inputs.inc"

constexpr uint8_t n_ADC = DIM(_ADC_adc);
constexpr uint8_t n_ADC_spi = DIM(_ADC_spi);
constexpr uint8_t n_GPIO = DIM(_ADC_GPIOs);
constexpr uint8_t n_inputs = DIM(_ADC_inputs);

static_assert(n_inputs <= MAX_ADC_INPUTS, "Too many ADC inputs");
static_assert(n_inputs <= MAX_ANALOG_INPUTS, "Too many analog inputs");

static bool adc_init()
{
  bool success = stm32_hal_adc_init(_ADC_adc, n_ADC, _ADC_inputs, _ADC_GPIOs, n_GPIO);
#if defined(ADC_SPI)
  if (n_ADC_spi > 0) ads79xx_init(&_ADC_spi[0]);
#endif
  return success;
}

#if defined(ADC_SLEEP)
// A read takes about 0.2 ms on STM32F4. The mixer has the highest priority:
// let it sleep meanwhile, so that the other tasks can use this time.

static StaticSemaphore_t _adc_done_struct;
static SemaphoreHandle_t _adc_done = nullptr;

static void adc_done_isr()
{
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(_adc_done, &woken);
  portYIELD_FROM_ISR(woken);
}

static void adc_prepare_sleep()
{
  // Before the scheduler runs, creating the semaphore would leave the
  // interrupts masked: these reads are waited for without sleeping
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return;

  if (!_adc_done) {
    _adc_done = xSemaphoreCreateBinaryStatic(&_adc_done_struct);
    stm32_hal_adc_set_completed_cb(adc_done_isr);
  }

  // left over from a read that was not waited for in time
  xSemaphoreTake(_adc_done, 0);
}
#endif

static bool adc_start_read()
{
#if defined(ADC_SLEEP)
  adc_prepare_sleep();
#endif
  bool success = stm32_hal_adc_start_read(_ADC_adc, n_ADC, _ADC_inputs, n_inputs);
#if defined(ADC_SPI)
  if (n_ADC_spi > 0) {
    success = success && ads79xx_adc_start_read(&_ADC_spi[0], _ADC_inputs);
  }
#endif
  return success;
}

static void adc_wait_completion()
{
#if defined(ADC_SPI)
  // ADS79xx does all the work in the completion function
  // so it's probably better to poll it first
  if (n_ADC_spi > 0) ads79xx_adc_wait_completion(&_ADC_spi[0], _ADC_inputs);
#endif
  bool poll = true;
#if defined(ADC_SLEEP)
  if (_adc_done && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING &&
      timersStartAdcTimeout(ADC_SAMPLING_TIMEOUT_US)) {
    // Both completion and the 500 us alarm wake us. Two ticks are only
    // a failsafe if the timer interrupt itself stops working.
    xSemaphoreTake(_adc_done, 2);
    timersCancelAdcTimeout();
    poll = false;
  }
#endif
  stm32_hal_adc_wait_completion(poll);
#if defined(SIXPOS_SWITCH_INDEX)
  sixPosUpdateFromAdc();
#endif
}

const etx_hal_adc_driver_t _adc_driver = {
  .inputs = _hal_inputs,
  .default_pots_cfg = _pot_default_config,
  .init = adc_init,
  .start_conversion = adc_start_read,
  .wait_completion = adc_wait_completion,
  .set_input_mask = stm32_hal_set_inputs_mask,
  .get_input_mask = stm32_hal_get_inputs_mask,
};

#if defined(PWM_STICKS)
#include "stm32_gpio.h"

static const stick_pwm_timer_t _sticks_timer = {
  .GPIOx = PWM_GPIO,
  .GPIO_Pin = PWM_GPIOA_PINS,
  .GPIO_Alternate = PWM_GPIO_AF,
  .TIMx = PWM_TIMER,
  .TIM_IRQn = PWM_IRQn,
  .TIM_Freq = PWM_TIMER_FREQ,
};

#if !defined(PWM_IRQHandler)
  #error "Missing PWM_IRQHandler"
#endif

static_assert(DIM(_PWM_inputs) <= MAX_STICKS, "too many PWM inputs");

extern "C" void PWM_IRQHandler(void)
{
  sticks_pwm_isr(&_sticks_timer, _PWM_inputs, DIM(_PWM_inputs));
}

static bool pwm_gimbal_init()
{
  return sticks_pwm_detect(&_sticks_timer, _PWM_inputs, DIM(_PWM_inputs));
}

#endif

typedef bool (*gimbal_driver_t)();

const gimbal_driver_t gimbal_drivers[] = {
#if defined(PWM_STICKS)
    pwm_gimbal_init,
#endif
#if defined(FLYSKY_GIMBAL)
    flysky_gimbal_init,
#endif
};

void gimbalsDetect()
{
  unsigned idx = 0;
  bool detected = false;

  while (idx < DIM(gimbal_drivers) && !detected) {
    detected = gimbal_drivers[idx++]();
  }
}
