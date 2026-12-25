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

#include "tp_st1633.h"

#include <stdlib.h>

#include "debug.h"
#include "delays_driver.h"
#include "hal.h"
#include "hal/gpio.h"
#include "hal/i2c_driver.h"
#include "stm32_gpio.h"
#include "stm32_i2c_driver.h"
#include "timers_driver.h"
#include "touch_latch.h"

#include "os/task.h"
#include "os/time.h"

// Register map as in the Linux driver (drivers/input/touchscreen/st1232.c)
#define ST1633_I2C_ADDR         0x55
#define ST1633_REG_STATUS       0x01
#define ST1633_REG_XY_RES       0x04
#define ST1633_REG_XY_COORD     0x12

#define ST1633_STATUS_NORMAL    0x00
#define ST1633_STATUS_IDLE      0x04

#define ST1633_FINGER_LEN       4    // bytes per finger, only one is read
#define ST1633_I2C_TIMEOUT      10   // ms
#define ST1633_READY_TIMEOUT    200  // ms
#define ST1633_POLL_TICKS       3    // x 10 ms
#define ST1633_RETRY_PERIOD     500  // ms, once the controller stops answering

bool touchST1633Flag = false;
uint16_t touchST1633ResX = LCD_W;
uint16_t touchST1633ResY = LCD_H;
uint16_t touchST1633RawX = 0;
uint16_t touchST1633RawY = 0;
uint32_t touchST1633hiccups = 0;

static TouchLatch latch;

// Set by the timers task when a read fails, cleared by the UI task once the
// controller answers again. Only one of them uses the bus at a time.
static volatile bool busFailed = false;
static uint32_t lastTry = 0;
static uint32_t retryPeriod = 0;

static TouchState internalTouchState = {};

static bool I2C_ST1633_ReadRegister(uint8_t reg, uint8_t* buf, uint8_t len)
{
  if (stm32_i2c_master_tx(TOUCH_I2C_BUS, ST1633_I2C_ADDR, &reg, 1,
                          ST1633_I2C_TIMEOUT) < 0)
    return false;

  return stm32_i2c_master_rx(TOUCH_I2C_BUS, ST1633_I2C_ADDR, buf, len,
                             ST1633_I2C_TIMEOUT) >= 0;
}

static bool waitReady()
{
  uint32_t start = timersGetMsTick();
  do {
    uint8_t status;
    if (I2C_ST1633_ReadRegister(ST1633_REG_STATUS, &status, 1) &&
        (status == ST1633_STATUS_NORMAL || status == ST1633_STATUS_IDLE))
      return true;
    delay_ms(2);
  } while (timersGetMsTick() - start < ST1633_READY_TIMEOUT);

  return false;
}

bool touchST1633Init()
{
  // Not ready in time: go on, reading the resolution decides
  if (!waitReady()) {
    TRACE("ST1633 not ready");
  }

  uint8_t buf[3] = {0};
  if (!I2C_ST1633_ReadRegister(ST1633_REG_XY_RES, buf, sizeof(buf))) {
    TRACE("ST1633 chip NOT FOUND");
    return false;
  }

  uint16_t resX = ((buf[0] & 0x70u) << 4) | buf[1];
  uint16_t resY = ((buf[0] & 0x07u) << 8) | buf[2];
  if (resX == 0 || resY == 0) {
    TRACE("ST1633 ERROR: invalid resolution %u x %u", resX, resY);
    return false;
  }

  touchST1633ResX = resX;
  touchST1633ResY = resY;
  touchST1633Flag = true;
  busFailed = false;
  TRACE("ST1633 chip detected, resolution %u x %u", resX, resY);
  return true;
}

static void reInitBus()
{
  if (stm32_i2c_deinit(TOUCH_I2C_BUS) < 0) {
    TRACE("ST1633 ERROR: I2C de-init failed");
  }

  // If de-init fails, try to re-init anyway
  if (i2c_init(TOUCH_I2C_BUS) < 0) {
    TRACE("ST1633 ERROR: i2c_init failed");
  }
}

static void resetChip()
{
  gpio_clear(TOUCH_RST_GPIO);
  delay_us(200);
  gpio_set(TOUCH_RST_GPIO);
}

// Only the first finger is used. Layout (4 bytes per finger):
//   [0] bit7 valid | bits6:4 X[10:8] | bits2:0 Y[10:8]
//   [1] X[7:0]
//   [2] Y[7:0]
static bool readFinger(bool& touched, uint16_t& x, uint16_t& y)
{
  uint8_t buf[ST1633_FINGER_LEN];
  if (!I2C_ST1633_ReadRegister(ST1633_REG_XY_COORD, buf, sizeof(buf)))
    return false;

  touched = (buf[0] & 0x80u) != 0;
  if (touched) {
    touchST1633RawX = ((buf[0] & 0x70u) << 4) | buf[1];
    touchST1633RawY = ((buf[0] & 0x07u) << 8) | buf[2];

    // Scale from the controller's resolution to the screen's
    uint32_t sx = ((uint32_t)touchST1633RawX * LCD_W) / touchST1633ResX;
    uint32_t sy = ((uint32_t)touchST1633RawY * LCD_H) / touchST1633ResY;
    if (sx > LCD_W - 1) sx = LCD_W - 1;
    if (sy > LCD_H - 1) sy = LCD_H - 1;

    // The panel's X axis runs from right to left
    x = (LCD_W - 1) - sx;
    y = sy;
  }

  return true;
}

// Called every 10 ms by the timers task, so that short taps are seen even when
// the UI task is slow. One read takes about 0.2 ms.
void touchST1633Poll()
{
  if (!touchST1633Flag || busFailed) return;

  static uint8_t ticks = 0;
  if (++ticks < ST1633_POLL_TICKS) return;
  ticks = 0;

  // On a stuck bus the read would wait for 25 ms, and with it the keys
  bool touched = false;
  uint16_t x = 0, y = 0;
  if (!stm32_i2c_is_busy(TOUCH_I2C_BUS) && readFinger(touched, x, y)) {
    latch.sample(touched, x, y, time_get_ms());
  } else {
    // This task must not wait for the bus to recover: the UI task does it, and
    // polling stops until then
    retryPeriod = 0;
    busFailed = true;
  }
}

static void recover()
{
  if (time_get_ms() - lastTry < retryPeriod) return;

  touchST1633hiccups++;
  TRACE("ST1633 I2C read error");

  // Try once more on a fresh bus. If that fails too, release the touch and
  // reset the controller: it has the whole retry period to come back.
  bool touched = false;
  uint16_t x = 0, y = 0;
  reInitBus();
  bool success = readFinger(touched, x, y);
  latch.sample(touched, x, y, time_get_ms());
  if (success) {
    busFailed = false;
  } else {
    resetChip();
    retryPeriod = ST1633_RETRY_PERIOD;
    lastTry = time_get_ms();
  }
}

bool touchST1633EventOccured()
{
  if (busFailed) recover();

  // The timers task has a higher priority than this one
  scheduler_suspend();
  bool event = latch.next(internalTouchState);
  scheduler_resume();
  return event;
}

TouchState touchST1633Read() { return internalTouchState; }
