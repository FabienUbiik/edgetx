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

// A press that begins and ends between two passes of the UI task used to be
// lost. It is now given back, but with care: pressing again on a frozen screen
// must not confirm a question that was not on the screen yet.
//
// - A press that is over only counts when it is recent and began after the
//   result of the last input was shown. Otherwise it is lost as before.
// - A press that is still held when it is read counts as before, except when it
//   follows one that was given back: then it must have begun after the result
//   of that one was shown. Without this, giving back the first press would let
//   the second one confirm more often than before.
//
// A question that a script shows by itself, without any input, is not known
// here: the script has to protect it.
class TapGuard
{
 public:
  static constexpr uint32_t MAX_AGE = 300;  // ms

  // Something was done that can change what is on the screen
  void changed() { input.start(); }

  // A press that would have been lost was given to the UI
  void gaveBack()
  {
    input.start();
    givenBack.start();
    careful = true;
  }

  // The screen was drawn. Lua widgets read one event each time they are drawn:
  // as long as events wait, their result cannot be seen.
  void pictureShown(uint32_t now, bool eventsWaiting)
  {
    input.pictureShown(now, eventsWaiting);
    givenBack.pictureShown(now, eventsWaiting);
  }

  // For a press that is over and began 'age' ms ago
  bool allowsTap(uint32_t age, uint32_t now) const
  {
    return age <= MAX_AGE && input.wasSeen(age, now);
  }

  // For a press that is still held and began 'age' ms ago
  bool allowsPress(uint32_t age, uint32_t now)
  {
    if (careful && !givenBack.wasSeen(age, now)) return false;
    careful = false;
    return true;
  }

 private:
  // Waits until the result of an input is on the screen
  class Result
  {
   public:
    void start()
    {
      pictures = PICTURES;
      passes = 0;
    }

    void pictureShown(uint32_t now, bool eventsWaiting)
    {
      if (pictures == 0) return;
      if (eventsWaiting && ++passes < MAX_PASSES) return;
      if (--pictures == 0) shownAt = now;
    }

    // Did a press that began 'age' ms ago begin after that?
    bool wasSeen(uint32_t age, uint32_t now) const
    {
      return pictures == 0 && age < now - shownAt;
    }

   private:
    // A script may handle an event after it has drawn: its result is then in
    // the next picture
    static constexpr uint8_t PICTURES = 2;
    // In case nothing reads the events
    static constexpr uint8_t MAX_PASSES = 16;

    uint32_t shownAt = 0;
    uint8_t pictures = 0;
    uint8_t passes = 0;
  };

  Result input;      // the last input of any kind
  Result givenBack;  // the last press that was given back
  bool careful = false;
};
