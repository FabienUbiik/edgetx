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

#include <gtest/gtest.h>

#if defined(COLORLCD)

#include "fonts.h"

// The letter after the last one of a range does not belong to that range
TEST(Fonts, letterAfterARange)
{
  for (int i = 0; i < FONTS_COUNT; i += 1) {
    const lv_font_t* font = getFont(LcdFlags(i) << 8u);
    auto dsc = (const lv_font_fmt_txt_dsc_t*)font->dsc;

    for (int r = 0; r < dsc->cmap_num; r += 1) {
      const uint32_t letter =
          dsc->cmaps[r].range_start + dsc->cmaps[r].range_length;

      bool in_other_range = false;
      for (int o = 0; o < dsc->cmap_num; o += 1) {
        if (letter - dsc->cmaps[o].range_start < dsc->cmaps[o].range_length)
          in_other_range = true;
      }
      if (in_other_range) continue;

      lv_font_glyph_dsc_t glyph;
      EXPECT_FALSE(font->get_glyph_dsc(font, &glyph, letter, 0))
          << "font " << i << ", letter " << letter;
    }
  }
}

// The plus-minus sign is in none of the fonts. It follows the degree sign,
// which is the last letter of the two largest ones.
TEST(Fonts, plusMinusSign)
{
  EXPECT_EQ(getTextWidth("\u00B1", 0, FONT(XXL)), 0);
  EXPECT_EQ(getTextWidth("\u00B1", 0, FONT(LXL)), 0);
  EXPECT_EQ(getTextWidth("5\u00B1", 0, FONT(XXL)),
            getTextWidth("5", 0, FONT(XXL)));
}

#endif
