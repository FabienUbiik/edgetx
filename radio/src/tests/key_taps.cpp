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

#if defined(COLORLCD)

#include "LvglWrapper.h"
#include "button.h"
#include "keys.h"
#include "lua/lua_event.h"
#include "mainwindow.h"
#include "os/sleep.h"
#include "tap_guard.h"

#include "hal/rotary_encoder.h"

TEST(TapGuard, onlyRecentPresses)
{
  TapGuard guard;
  EXPECT_TRUE(guard.allowsTap(100, 5000));
  EXPECT_TRUE(guard.allowsTap(TapGuard::MAX_AGE, 5000));
  EXPECT_FALSE(guard.allowsTap(TapGuard::MAX_AGE + 1, 5000));
}

TEST(TapGuard, waitsForTheResultOfTheLastPress)
{
  TapGuard guard;
  guard.changed();
  EXPECT_FALSE(guard.allowsTap(100, 5000));
  guard.pictureShown(5000, false);
  EXPECT_FALSE(guard.allowsTap(10, 5050));  // the result may be in the next one
  guard.pictureShown(5150, false);

  EXPECT_FALSE(guard.allowsTap(151, 5300));  // began before the picture
  EXPECT_FALSE(guard.allowsTap(150, 5300));
  EXPECT_TRUE(guard.allowsTap(149, 5300));
  guard.pictureShown(5300, false);  // more pictures do not matter
  EXPECT_TRUE(guard.allowsTap(149, 5300));

  // also when the clock wraps
  guard.changed();
  guard.pictureShown(UINT32_MAX - 200, false);
  guard.pictureShown(UINT32_MAX - 99, false);
  EXPECT_TRUE(guard.allowsTap(149, 50));
  EXPECT_FALSE(guard.allowsTap(151, 50));
}

TEST(TapGuard, waitsForTheEventsOfTheWidget)
{
  TapGuard guard;
  guard.changed();
  for (int i = 0; i < 3; i++) guard.pictureShown(5000, true);
  EXPECT_FALSE(guard.allowsTap(10, 5100));
  guard.pictureShown(5100, false);
  EXPECT_FALSE(guard.allowsTap(10, 5200));
  guard.pictureShown(5200, false);
  EXPECT_TRUE(guard.allowsTap(10, 5300));

  // but not for ever
  guard.changed();
  for (int i = 0; i < 30; i++) guard.pictureShown(6000, true);
  EXPECT_TRUE(guard.allowsTap(10, 6100));
}

TEST(TapGuard, heldPressesCountExceptAfterOneThatWasGivenBack)
{
  TapGuard guard;
  guard.changed();
  EXPECT_TRUE(guard.allowsPress(10, 5000));

  guard.gaveBack();
  guard.changed();  // its release
  EXPECT_FALSE(guard.allowsPress(10, 5000));
  guard.pictureShown(5000, false);
  guard.pictureShown(5100, false);
  EXPECT_FALSE(guard.allowsPress(120, 5200));
  EXPECT_TRUE(guard.allowsPress(90, 5200));

  // that one was not given back
  guard.changed();
  EXPECT_TRUE(guard.allowsPress(10, 5200));

  // held for long, but it began after the picture
  guard.gaveBack();
  guard.pictureShown(6000, false);
  guard.pictureShown(6100, false);
  EXPECT_TRUE(guard.allowsPress(TapGuard::MAX_AGE + 500, 7000));

  // once that result was shown, what is done later does not matter
  guard.gaveBack();
  guard.pictureShown(8000, false);
  guard.changed();
  guard.pictureShown(8100, false);
  guard.changed();
  EXPECT_FALSE(guard.allowsTap(10, 8200));
  EXPECT_TRUE(guard.allowsPress(90, 8200));
}

class KeyTaps : public EdgeTxTest
{
 protected:
  void SetUp() override
  {
    EdgeTxTest::SetUp();
    savedTime = g_tmr10ms;
    for (int i = 0; i < MAX_KEYS; i++) simuSetKey(i, false);
    poll(10);
    while (getEvent()) {}
  }

  void TearDown() override
  {
    g_tmr10ms = savedTime;
    EdgeTxTest::TearDown();
  }

  tmr10ms_t savedTime;

  static void poll(int count)
  {
    for (int i = 0; i < count; i++) {
      g_tmr10ms++;
      keysPollingCycle();
    }
  }

  // shorter than one pass of the UI task
  static void tap(uint8_t key)
  {
    simuSetKey(key, true);
    poll(8);
    simuSetKey(key, false);
    poll(9);
  }
};

TEST_F(KeyTaps, releaseTellsWhenThePressWasNotRead)
{
  uint32_t age = 1;
  tap(KEY_ENTER);
  EXPECT_EQ(getEvent(&age), EVT_KEY_BREAK(KEY_ENTER));
  EXPECT_GE(age, 160u);
  EXPECT_LE(age, 200u);
  EXPECT_EQ(getEvent(&age), 0);
  EXPECT_EQ(age, 0u);

  // both read: only the first event tells
  simuSetKey(KEY_ENTER, true);
  poll(5);
  EXPECT_EQ(getEvent(&age), EVT_KEY_FIRST(KEY_ENTER));
  EXPECT_GE(age, 40u);
  EXPECT_LE(age, 60u);
  simuSetKey(KEY_ENTER, false);
  poll(9);
  EXPECT_EQ(getEvent(&age), EVT_KEY_BREAK(KEY_ENTER));
  EXPECT_EQ(age, 0u);

  // a long press that was not read before
  simuSetKey(KEY_ENTER, true);
  poll(36);
  EXPECT_EQ(getEvent(&age), EVT_KEY_LONG(KEY_ENTER));
  EXPECT_GE(age, 340u);
  simuSetKey(KEY_ENTER, false);
  poll(9);
  EXPECT_NE(getEvent(&age), 0);
  EXPECT_EQ(age, 0u);

  // two taps are one, the last one
  tap(KEY_ENTER);
  poll(20);
  tap(KEY_ENTER);
  EXPECT_EQ(getEvent(&age), EVT_KEY_BREAK(KEY_ENTER));
  EXPECT_LE(age, 200u);
  EXPECT_EQ(getEvent(&age), 0);

  // the press of one key is not the press of another one
  pushEvent(EVT_KEY_FIRST(KEY_ENTER));
  pushEvent(EVT_KEY_BREAK(KEY_EXIT));
  EXPECT_EQ(getEvent(&age), EVT_KEY_BREAK(KEY_EXIT));
  EXPECT_EQ(age, 0u);
}

// Presses of ENTER, from the key to the button that has the focus
TEST_F(KeyTaps, enterReachesTheButton)
{
  // no simulator front end to complete a refresh
  lcdSetFlushCb([](lv_disp_drv_t* disp, uint16_t*, const rect_t&) {
    lv_disp_flush_ready(disp);
  });
  lcdFlushed();

  auto lvgl = LvglWrapper::instance();
  int clicks = 0;
  auto button = new ButtonBase(MainWindow::instance(), {0, 0, 50, 50},
                               [&]() -> uint8_t { clicks++; return 0; });
  auto group = lv_group_create();
  auto oldGroup = lv_group_get_default();
  lv_indev_t* indev = nullptr;
  while ((indev = lv_indev_get_next(indev)))
    if (lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD) break;
  ASSERT_NE(indev, nullptr);
  auto indevGroup = indev->group;
  lv_group_add_obj(group, button->getLvObj());
  lv_group_focus_obj(button->getLvObj());
  lv_indev_set_group(indev, group);

  auto pass = [&]() { sleep_ms(35); lvgl->run(); };
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);

  tap(KEY_ENTER);
  pass();
  EXPECT_EQ(clicks, 1);
  pass();
  EXPECT_EQ(clicks, 1);

  // The result of the first press was just shown: this one began before
  tap(KEY_ENTER);
  pass();
  EXPECT_EQ(clicks, 1);

  // The same when the key is still down when it is read. Before the picture:
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  tap(KEY_ENTER);
  pass();
  EXPECT_EQ(clicks, 2);
  auto press = [&](int ticks) {
    simuSetKey(KEY_ENTER, true);
    poll(ticks);
    pass();
    pass();
    simuSetKey(KEY_ENTER, false);
    poll(9);
    pass();
  };
  press(5);
  EXPECT_EQ(clicks, 2);
  // just after it, but it began before:
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  tap(KEY_ENTER);
  pass();
  pass();
  EXPECT_EQ(clicks, 3);
  press(28);
  EXPECT_EQ(clicks, 3);
  // and later:
  sleep_ms(100);
  press(5);
  EXPECT_EQ(clicks, 4);

  // The result of the one that was given back was shown long ago: turning the
  // encoder does not matter for a press that is read as usual
  extern volatile rotenc_t rotencValue;
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  tap(KEY_ENTER);
  for (int i = 0; i < 4; i++) pass();
  EXPECT_EQ(clicks, 5);
  rotencValue = rotencValue + ROTARY_ENCODER_GRANULARITY;
  pass();
  press(5);
  EXPECT_EQ(clicks, 6);
  clicks = 4;

  // Another key may have changed the screen
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  tap(KEY_PAGEDN);
  pass();
  tap(KEY_ENTER);
  pass();
  EXPECT_EQ(clicks, 4);

  // or another window
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  LvglWrapper::screenChanged();
  tap(KEY_ENTER);
  pass();
  EXPECT_EQ(clicks, 4);

  // The encoder moved: something else may be selected by now
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  rotencValue = rotencValue + ROTARY_ENCODER_GRANULARITY;
  tap(KEY_ENTER);
  pass();
  EXPECT_EQ(clicks, 4);
  clicks = 1;

  // Several taps on a frozen screen are one at most
  for (int i = 0; i < 4; i++) pass();
  sleep_ms(TapGuard::MAX_AGE);
  tap(KEY_ENTER);
  tap(KEY_ENTER);
  tap(KEY_ENTER);
  pass();
  for (int i = 0; i < 4; i++) pass();
  EXPECT_EQ(clicks, 2);

  // Too old
  sleep_ms(TapGuard::MAX_AGE);
  tap(KEY_ENTER);
  g_tmr10ms += 30;
  pass();
  for (int i = 0; i < 4; i++) pass();
  EXPECT_EQ(clicks, 2);

  // A press that is read in two passes always counts, as before
  for (int n = 3; n < 6; n++) {
    simuSetKey(KEY_ENTER, true);
    poll(5);
    pass();
    simuSetKey(KEY_ENTER, false);
    poll(9);
    pass();
    EXPECT_EQ(clicks, n);
  }

  lv_indev_set_group(indev, indevGroup);
  lv_group_set_default(oldGroup);
  lv_group_del(group);
  button->deleteLater();
  MainWindow::instance()->run();

  // Restore simulator LCD callbacks
  lcdInit();
}

#endif
