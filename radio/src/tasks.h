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

#include "os/task.h"

// stack sizes should be in multiples of 8 for better alignment
#if defined (COLORLCD)
  // 28 KB: 4 KB more are used as fast memory by lua/widgets_allocator.cpp
  #define MENUS_STACK_SIZE     (7 * 1024)
#else
  #define MENUS_STACK_SIZE     2000
#endif

#if !defined(DEBUG)
#if defined(RADIO_TX16S)
// The most that it needs (tools/stack_usage.py) and 25% to spare. Measured
// with the default build options: check again when these change
#define MIXER_STACK_SIZE       394
#else
#define MIXER_STACK_SIZE       400
#endif
#if FF_FS_EXFAT
#define AUDIO_STACK_SIZE       512
#else
#define AUDIO_STACK_SIZE       400
#endif
#else
#define MIXER_STACK_SIZE       512
#define AUDIO_STACK_SIZE       512
#endif

// Nested calls of a Lua script get an error once only this much (in bytes) is
// left of the menus stack. The functions they call must still fit: opening a
// PNG image takes about 10 KB
#if defined(COLORLCD)
  #define LUA_STACK_RESERVE    (12 * 1024)
#endif

// only consumed with CLI build option
#if defined(RADIO_TX16S) && !defined(DEBUG)
// The most that it needs (tools/stack_usage.py) and 25% to spare. As for
// the mixer, with the default options. Debug builds have more commands
#define CLI_STACK_SIZE         668
#else
#define CLI_STACK_SIZE         1024
#endif

#if defined(FREE_RTOS)
#define MIXER_TASK_PRIO        (tskIDLE_PRIORITY + 4)
#define AUDIO_TASK_PRIO        (tskIDLE_PRIORITY + 3) // Note: FreeRTOSConfig.h defines software timers as priority 2
#define MENUS_TASK_PRIO        (tskIDLE_PRIORITY + 1)
#define CLI_TASK_PRIO          (tskIDLE_PRIORITY + 1)
#else
#define MIXER_TASK_PRIO        (4)
#define AUDIO_TASK_PRIO        (2)
#define MENUS_TASK_PRIO        (1)
#define CLI_TASK_PRIO          (1)
#endif


extern task_handle_t menusTaskId;

#if defined(TP_ST1633) && !defined(SIMU)
extern task_handle_t touchTaskId;
#endif

#if defined(AUDIO)
extern task_handle_t audioTaskId;
#endif

#if defined(CLI)
extern task_handle_t cliTaskId;
#endif

void tasksStart();

extern volatile uint16_t timeForcePowerOffPressed;
inline void resetForcePowerOffRequest()
{
  timeForcePowerOffPressed = 0;
}
