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

#include "gtests.h"

#if defined(HARDWARE_TOUCH)

#include "LvglWrapper.h"
#include "button.h"
#include "lua/lua_event.h"
#include "lua/lua_widget.h"
#include "mainwindow.h"
#include "os/sleep.h"
#include "os/time.h"
#include "tap_guard.h"
#include "targets/horus/touch_latch.h"

TEST(TouchLatch, eventsOfASlowTouch)
{
  TouchLatch latch;
  TouchState st = {};
  EXPECT_FALSE(latch.next(st));

  latch.sample(true, 100, 50, 1000);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_EQ(st.x, 100);
  EXPECT_EQ(st.startY, 50);
  EXPECT_EQ(st.time, 1000u);
  EXPECT_FALSE(st.late);

  latch.sample(true, 103, 50, 1030);  // not a slide yet
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_EQ(st.x, 100);
  EXPECT_EQ(st.deltaX, 3);

  latch.sample(true, 120, 40, 1060);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_SLIDE);
  EXPECT_EQ(st.x, 120);
  EXPECT_EQ(st.deltaY, -10);

  latch.sample(false, 0, 0, 1090);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_SLIDE_END);
  EXPECT_EQ(st.time, 1090u);
  EXPECT_FALSE(latch.next(st));
  EXPECT_EQ(st.event, TE_NONE);
}

TEST(TouchLatch, tapThatWasNotRead)
{
  TouchLatch latch;
  TouchState st = {};
  latch.sample(true, 100, 50, 1000);
  latch.sample(false, 0, 0, 1060);
  latch.sample(false, 0, 0, 1090);

  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_TRUE(st.late);
  EXPECT_EQ(st.x, 100);
  EXPECT_EQ(st.time, 1000u);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_FALSE(st.late);
  EXPECT_EQ(st.time, 1060u);
  EXPECT_FALSE(latch.next(st));
}

TEST(TouchLatch, duplicateInterruptAndPollSamplesKeepOneTap)
{
  TouchLatch latch;
  TouchState st = {};
  latch.sample(true, 100, 50, 1000);   // interrupt
  latch.sample(true, 100, 50, 1005);   // other edge of the pulse
  latch.sample(true, 100, 50, 1035);   // no more interrupts
  latch.sample(false, 0, 0, 1065);     // timeout catches the release
  latch.sample(false, 0, 0, 1070);     // late interrupt

  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_EQ(st.time, 1000u);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_EQ(st.time, 1065u);
  EXPECT_FALSE(latch.next(st));
}

TEST(TouchLatch, missedSwipeIsNotATapAtItsEndpoint)
{
  TouchLatch latch;
  TouchState st = {};
  latch.sample(true, 30, 50, 1000);
  latch.sample(true, 130, 50, 1030);
  latch.sample(true, 230, 50, 1060);
  latch.sample(false, 0, 0, 1090);
  EXPECT_FALSE(latch.next(st));

  // The next tap still works, including small movements.
  latch.sample(true, 100, 50, 1100);
  latch.sample(true, 100, 50 + SLIDE_RANGE - 1, 1130);
  latch.sample(false, 0, 0, 1160);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_TRUE(st.late);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_FALSE(latch.next(st));
}

TEST(TouchLatch, gradualSwipeBackToOriginSupersedesAnOlderTap)
{
  TouchLatch latch;
  TouchState st = {};
  latch.sample(true, 10, 10, 1000);
  latch.sample(false, 0, 0, 1030);
  latch.sample(true, 100, 50, 1100);
  latch.sample(true, 100, 50 - SLIDE_RANGE / 2, 1130);
  latch.sample(true, 100, 50 - SLIDE_RANGE, 1160);
  latch.sample(true, 100, 50, 1190);
  latch.sample(false, 0, 0, 1220);
  EXPECT_FALSE(latch.next(st));
}

TEST(TouchLatch, liveSwipeKeepsItsOriginAndMoveBeforeRelease)
{
  TouchLatch latch;
  TouchState st = {};
  latch.sample(true, 30, 50, 1000);
  latch.sample(true, 130, 50, 1030);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_EQ(st.x, 30);
  latch.sample(true, 230, 50, 1060);
  latch.sample(false, 0, 0, 1090);
  latch.sample(true, 45, 15, 1120);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_SLIDE);
  EXPECT_EQ(st.deltaX, 200);
  EXPECT_TRUE(st.late);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_SLIDE_END);
  EXPECT_EQ(st.time, 1090u);
  ASSERT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_EQ(st.x, 45);
}

TEST(TouchLatch, onlyTheLastTapIsKept)
{
  TouchLatch latch;
  TouchState st = {};
  for (int i = 0; i < 4; i++) {
    latch.sample(true, 100 + i, 50, 1000 + 100 * i);
    latch.sample(false, 0, 0, 1050 + 100 * i);
  }
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.x, 103);
  EXPECT_TRUE(st.late);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_FALSE(latch.next(st));

  // a finger that is still there comes before a tap
  latch.sample(true, 10, 10, 2000);
  latch.sample(false, 0, 0, 2050);
  latch.sample(true, 20, 20, 2100);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.x, 20);
  EXPECT_FALSE(st.late);
  latch.sample(false, 0, 0, 2150);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_FALSE(latch.next(st));
}

TEST(TouchLatch, newTouchBeforeTheReleaseWasRead)
{
  TouchLatch latch;
  TouchState st = {};
  latch.sample(true, 10, 10, 1000);
  EXPECT_TRUE(latch.next(st));
  latch.sample(false, 0, 0, 1050);
  latch.sample(true, 90, 90, 1100);

  // two touches, not a slide from one to the other
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_EQ(st.x, 10);
  EXPECT_EQ(st.time, 1050u);
  EXPECT_TRUE(st.late);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_EQ(st.x, 90);

  // the same, but the second one is over as well
  latch.sample(false, 0, 0, 1150);
  latch.sample(true, 40, 40, 1200);
  latch.sample(false, 0, 0, 1250);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_UP);
  EXPECT_EQ(st.time, 1150u);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.event, TE_DOWN);
  EXPECT_TRUE(st.late);
  EXPECT_TRUE(latch.next(st));
  EXPECT_EQ(st.time, 1250u);
  EXPECT_FALSE(latch.next(st));
}

// From the touch panel to the button below the finger
TEST_F(EdgeTxTest, touchTapsReachTheButton)
{
  extern TouchState simTouchState;
  extern bool (*simTouchNext)(TouchState&);
  extern bool boardBacklightOn;

  // the first touch only turns the backlight on when it is off
  bool backlight = boardBacklightOn;
  boardBacklightOn = true;

  // no simulator front end to complete a refresh
  lcdSetFlushCb([](lv_disp_drv_t* disp, uint16_t*, const rect_t&) {
    lv_disp_flush_ready(disp);
  });
  lcdFlushed();

  auto lvgl = LvglWrapper::instance();
  int clicks = 0;
  auto button = new ButtonBase(MainWindow::instance(), {0, 0, LCD_W, LCD_H},
                               [&]() -> uint8_t { clicks++; return 0; });
  lv_obj_move_foreground(button->getLvObj());

  static TouchLatch latch;
  latch = TouchLatch();
  simTouchState = {};
  simTouchNext = [](TouchState& st) { return latch.next(st); };
  auto pass = [&]() {
    sleep_ms(35);
    lvgl->run();
  };
  auto tap = [&]() {
    latch.sample(true, 100, 100, time_get_ms() - 100);
    latch.sample(false, 0, 0, time_get_ms() - 40);
  };
  auto wait = [&]() {
    for (int i = 0; i < 4; i++) pass();
    sleep_ms(TapGuard::MAX_AGE);
  };
  wait();

  tap();
  pass();
  EXPECT_EQ(clicks, 1);
  EXPECT_NEAR(LvglWrapper::getTouchDuration(250), 60, 5);

  // The result of the first tap is not on the screen yet
  tap();
  pass();
  pass();
  EXPECT_EQ(clicks, 1);

  // The same when the finger is still there when it is read
  wait();
  tap();
  pass();
  pass();
  EXPECT_EQ(clicks, 2);
  latch.sample(true, 100, 100, time_get_ms());
  for (int i = 0; i < 4; i++) pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  pass();
  EXPECT_EQ(clicks, 2);
  // but the next one counts
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 3);

  // A second touch that began before the release of the first one was read
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 4);
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  // and a third one, before the result of the first one was shown
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 4);

  // One that is ignored does not hide the next one
  wait();
  latch.sample(true, 100, 100, time_get_ms() - TapGuard::MAX_AGE - 20);
  latch.sample(false, 0, 0, time_get_ms() - 200);
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 5);
  wait();
  latch.sample(true, 100, 100, time_get_ms() - TapGuard::MAX_AGE - 20);
  latch.sample(false, 0, 0, time_get_ms() - 200);
  pass();
  // read one pass later, it would be over and too old
  latch.sample(true, 100, 100, time_get_ms() - TapGuard::MAX_AGE + 50);
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 6);

  // The first touch only turns the backlight on. The next one began in the dark
  wait();
  boardBacklightOn = false;
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  boardBacklightOn = true;
  tap();
  pass();
  pass();
  EXPECT_EQ(clicks, 6);

  // Touches that seem long because the UI is slow
  auto touchOf = [&](uint32_t real, uint32_t read) {
    uint32_t start = time_get_ms();
    latch.sample(true, 100, 100, start);
    pass();
    sleep_ms(read - 35);
    latch.sample(false, 0, 0, start + real);
    pass();
    return LvglWrapper::getTouchDuration(100);
  };
  wait();
  EXPECT_EQ(touchOf(60, 150), 60u);
  // as after a press that was given back
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 7);
  // this one began before the result of another one was shown
  wait();
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_GE(touchOf(60, 150), 150u);
  // so did this one, and another one began before its release was read
  wait();
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  EXPECT_GT(LvglWrapper::getTouchDuration(250), 250u);
  latch.sample(false, 0, 0, time_get_ms());
  // not too early: it counts
  wait();
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  EXPECT_LE(LvglWrapper::getTouchDuration(250), 250u);
  latch.sample(false, 0, 0, time_get_ms());

#if defined(LUA)
  // The release of ENTER in a Lua widget has nothing to do with that touch
  struct Handler : public LuaEventHandler {
    void add(Window* w) { setupHandler(w); }
    void remove(Window* w) { removeHandler(w); }
  } handler;
  wait();
  touchOf(60, 300);
  EXPECT_LE(LvglWrapper::getTouchDuration(250), 250u);
  wait();
  handler.add(button);
  lv_event_send(button->getLvObj(), LV_EVENT_RELEASED, nullptr);
  handler.remove(button);
  clicks = 0;
  latch.sample(true, 100, 100, time_get_ms());
  pass();
  latch.sample(false, 0, 0, time_get_ms());
  pass();
  EXPECT_EQ(clicks, 1);
  luaEmptyEventBuffer();
#endif

  wait();
  // too long in the samples only
  EXPECT_LE(touchOf(110, 80), 100u);
  wait();
  EXPECT_GE(touchOf(150, 150), 150u);
  clicks = 1;

  // Too old
  wait();
  latch.sample(true, 100, 100, time_get_ms() - TapGuard::MAX_AGE - 20);
  latch.sample(false, 0, 0, time_get_ms() - 200);
  pass();
  pass();
  EXPECT_EQ(clicks, 1);

  // Several taps on a frozen screen are one
  wait();
  tap();
  tap();
  pass();
  tap();
  pass();
  wait();
  EXPECT_EQ(clicks, 2);

  // A touch that is read while the finger is there always counts, as before
  for (int n = 3; n < 6; n++) {
    latch.sample(true, 100, 100, time_get_ms());
    pass();
    latch.sample(false, 0, 0, time_get_ms());
    pass();
    EXPECT_EQ(clicks, n);
  }

  pass();
  boardBacklightOn = backlight;
  simTouchNext = nullptr;
  simTouchState = {};
  button->deleteLater();
  MainWindow::instance()->run();

  // Restore simulator LCD callbacks
  lcdInit();
}

#endif
