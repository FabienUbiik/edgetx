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

#include "widgets_allocator.h"

#include <stdlib.h>
#include <string.h>

#include "definitions.h"
#include "lua_states.h"

// About half of what the interpreter reads and writes while it draws a widget
// is in a few small blocks: its state, its call records and its value stack.
// They are kept in the fast memory of the processor when they fit. All the
// rest is in the heap, in external memory on most of the radios.

#define FAST_CALL_RECORDS 32

struct FastMemory {
  uint8_t state[LUA_EXTRASPACE + sizeof(lua_State) + sizeof(global_State)];
  CallInfo calls[FAST_CALL_RECORDS];
  TValue stack[LUAI_FASTSTACK];
};

// 4 KB of it were given up by the menus stack, see tasks.h
static_assert(sizeof(void*) > 4 || sizeof(FastMemory) <= 5632,
              "Fast memory for the widgets is too large");

alignas(8) static FastMemory fast __CCMRAM;  // not cleared at startup

static bool stateUsed = false;
static uint32_t callsUsed = 0;   // 1 bit per record
static void* mainStack = nullptr;  // in fast.stack, or in the heap when larger

static void* allocBlock(size_t kind, size_t size)
{
  switch (kind) {
    case LUA_TTHREAD:
      // The first one is the whole state, the next ones are coroutines
      if (!stateUsed && size <= sizeof(fast.state)) {
        stateUsed = true;
        return fast.state;
      }
      break;

    case LUA_BLOCKCALLINFO:
      if (callsUsed != UINT32_MAX) {
        int i = __builtin_ctz(~callsUsed);
        callsUsed |= 1u << i;
        return &fast.calls[i];
      }
      break;

    case LUA_BLOCKSTACK:
      if (!mainStack) {
        mainStack = size <= sizeof(fast.stack) ? fast.stack : malloc(size);
        return mainStack;
      }
      break;
  }

  return malloc(size);
}

static void* resizeMainStack(size_t osize, size_t nsize)
{
  void* stack;

  if (nsize > sizeof(fast.stack)) {
    if (mainStack != fast.stack) {
      stack = realloc(mainStack, nsize);
    } else {
      stack = malloc(nsize);
      if (stack) memcpy(stack, fast.stack, osize);
    }
    if (!stack) return nullptr;
  } else {
    stack = fast.stack;
    if (mainStack != fast.stack) {
      memcpy(stack, mainStack, nsize < osize ? nsize : osize);
      free(mainStack);
    }
  }

  mainStack = stack;
  return stack;
}

static void freeBlock(void* ptr)
{
  auto call = (CallInfo*)ptr;

  if (ptr == fast.state) {
    stateUsed = false;
  } else if (call >= fast.calls && call < fast.calls + FAST_CALL_RECORDS) {
    callsUsed &= ~(1u << (call - fast.calls));
  } else {
    if (ptr != fast.stack) free(ptr);
    if (ptr == mainStack) mainStack = nullptr;
  }
}

void* luaWidgetsAlloc(void* ud, void* ptr, size_t osize, size_t nsize)
{
  (void)ud;

  if (nsize == 0) {
    if (ptr) freeBlock(ptr);
    return nullptr;
  }

  if (!ptr) return allocBlock(osize, nsize);
  if (ptr == mainStack) return resizeMainStack(osize, nsize);
  return realloc(ptr, nsize);
}
