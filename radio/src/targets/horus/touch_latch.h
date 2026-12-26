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
        hasMissed = false;
        moved = false;
        start = {x, y};
        downTime = now;
      } else if (abs(x - start.x) >= SLIDE_RANGE ||
                 abs(y - start.y) >= SLIDE_RANGE) {
        // Remember excursions even if the finger returns to its origin.
        moved = true;
        slide = {x, y};
      }
      last = {x, y};
    } else if (touching) {
      touching = false;
      if (told) {
        endOfTold = now;
        pendingSlide = moved;
        endSlide = slide;
      } else if (!moved) {
        missedUp = now;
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
        move(st, st.event == TE_DOWN && moved ? slide : last);
      } else if (st.event == TE_DOWN && pendingSlide) {
        // The UI saw the press but missed the move. Deliver it before
        // releasing, even if another finger is already down.
        move(st, endSlide);
        st.late = true;
      } else {
        // a new touch that began meanwhile comes after this release
        pendingSlide = false;
        st.event = (st.event == TE_SLIDE) ? TE_SLIDE_END : TE_UP;
        st.time = endOfTold;
        st.late = touching || hasMissed;
      }
      return true;
    }

    if (!touching && !hasMissed) {
      st.event = TE_NONE;
      return false;
    }
    told = touching;
    st.event = TE_DOWN;
    st.startX = st.x = start.x;
    st.startY = st.y = start.y;
    st.time = downTime;
    st.late = hasMissed;
    if (hasMissed) endOfTold = missedUp;
    hasMissed = false;
    return true;
  }

 private:
  struct Point {
    short x;
    short y;
  };

  Point start = {};
  Point last = {};
  Point slide = {};        // latest point outside the tap threshold
  Point endSlide = {};     // retained until the UI sees the release
  uint32_t downTime = 0;
  uint32_t missedUp = 0;
  uint32_t endOfTold = 0;  // release of the touch in the last events
  bool touching = false;
  bool moved = false;
  bool pendingSlide = false;
  bool told = false;       // the UI knows about the current touch
  bool hasMissed = false;

  static void move(TouchState& st, Point pos)
  {
    st.deltaX = pos.x - st.x;
    st.deltaY = pos.y - st.y;
    if (st.event == TE_SLIDE || abs(st.deltaX) >= SLIDE_RANGE ||
        abs(st.deltaY) >= SLIDE_RANGE) {
      st.event = TE_SLIDE;
      st.x = pos.x;
      st.y = pos.y;
    }
    st.time = 0;
  }
};
