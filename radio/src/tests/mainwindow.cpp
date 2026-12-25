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

// Only the address sanitizer can tell how much memory is in use
#if defined(__has_feature)
  #if __has_feature(address_sanitizer)
    #define COUNTS_MEMORY
  #endif
#endif
#if defined(__SANITIZE_ADDRESS__)
  #define COUNTS_MEMORY
#endif

#if defined(COLORLCD) && defined(COUNTS_MEMORY)

#include "location.h"
#include "mainwindow.h"

extern "C" size_t __sanitizer_get_current_allocated_bytes();

// The radio shuts the main window down when USB storage starts, and loads the
// background again when it ends
TEST(MainWindow, shutdownFreesTheBackground)
{
  simuFatfsSetPaths(TESTS_PATH, nullptr);
  auto window = MainWindow::instance();

  auto useUsbStorage = [=]() {
    window->setBackgroundImage("/images/color/bitmap_320x240.png");
    auto background = lv_obj_get_child(window->getLvObj(), 0);
    ASSERT_NE(background, nullptr);
    ASSERT_TRUE(lv_obj_check_type(background, &lv_canvas_class));
    window->shutdown();
  };

  useUsbStorage();
  const size_t used = __sanitizer_get_current_allocated_bytes();
  useUsbStorage();
  EXPECT_EQ(__sanitizer_get_current_allocated_bytes(), used);
}

#endif
