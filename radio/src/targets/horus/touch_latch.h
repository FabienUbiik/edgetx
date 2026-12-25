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
#include <stdlib.h>

#include "touch.h"

// Turns the samples of a polled touch controller into touch events. Samples
// come at a steady pace, events are read by the UI task, which may be much
// slower: a tap that is over before it was read is kept, but only the last one.
//
// sample() must not be interrupted by next() and the other way round.
class TouchLatch
{
 public:
  void sample(bool touched, short x, short y, uint32_t now)
  {
    if (touched) {
      if (!touching) {
        touching = true;
        told = false;
        last.down = now;
      }
      last.x = x;
      last.y = y;
    } else if (touching) {
      touching = false;
      last.up = now;
      if (told) {
        endOfTold = now;
      } else {
        missed = last;
        hasMissed = true;
      }
    }
  }

  // Returns true when there is an event in 'st'
  bool next(TouchState& st)
  {
    st.deltaX = 0;
    st.deltaY = 0;
    st.tapCount = 0;
    st.late = false;

    if (st.event == TE_DOWN || st.event == TE_SLIDE) {
      if (touching && told) {
        move(st);
      } else {
        // a new touch that began meanwhile comes after this release
        st.event = (st.event == TE_SLIDE) ? TE_SLIDE_END : TE_UP;
        st.time = endOfTold;
        st.late = touching || hasMissed;
      }
      return true;
    }

    if (touching) {
      told = true;
      down(st, last);
    } else if (hasMissed) {
      endOfTold = missed.up;
      down(st, missed);
      st.late = true;
    } else {
      st.event = TE_NONE;
      return false;
    }
    hasMissed = false;
    return true;
  }

 private:
  struct Touch {
    short x;
    short y;
    uint32_t down;
    uint32_t up;
  };

  Touch last = {};         // the current touch, or the last one
  Touch missed = {};       // was over before it was read
  uint32_t endOfTold = 0;  // release of the touch in the last events
  bool touching = false;
  bool told = false;       // the UI knows about the current touch
  bool hasMissed = false;

  static void down(TouchState& st, const Touch& touch)
  {
    st.event = TE_DOWN;
    st.startX = st.x = touch.x;
    st.startY = st.y = touch.y;
    st.time = touch.down;
  }

  void move(TouchState& st) const
  {
    st.deltaX = last.x - st.x;
    st.deltaY = last.y - st.y;
    if (st.event == TE_SLIDE || abs(st.deltaX) >= SLIDE_RANGE ||
        abs(st.deltaY) >= SLIDE_RANGE) {
      st.event = TE_SLIDE;
      st.x = last.x;
      st.y = last.y;
    }
    st.time = 0;
  }
};
