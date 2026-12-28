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

#pragma once

#include <stdint.h>

#include "touch.h"

// Sitronix ST1633, used when no GT911 answers. Both use TOUCH_INT_GPIO.

extern bool touchST1633Flag;
extern uint16_t touchST1633ResX;  // resolution reported by the controller
extern uint16_t touchST1633ResY;
extern uint16_t touchST1633RawX;  // last raw coordinates
extern uint16_t touchST1633RawY;
extern uint32_t touchST1633hiccups;

// Look for the controller. The I2C bus is up and the reset pulse has been sent.
bool touchST1633Init();

// Read on interrupts or a polling timeout, independently of the UI and timers.
void touchST1633Task();
uint32_t touchST1633Interrupts();

// Read the next event. Returns true while the panel is touched, and once more
// for the release: an idle panel must not look like user activity.
bool touchST1633EventOccured();

// Last sampled state (no I2C access)
TouchState touchST1633Read();
