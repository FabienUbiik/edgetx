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

#include <lvgl/lvgl.h>
#include <lvgl/src/draw/sw/lv_draw_sw.h>
#include <string.h>

#include "draw_letter.h"
#include "fonts.h"

// The fast letters against LVGL's own, on the same background
TEST(DrawLetter, sameAsLvgl)
{
  static constexpr int W = 97;
  static constexpr int H = 71;
  // as in a partial refresh, the frame does not start at 0,0
  static constexpr int X = 13;
  static constexpr int Y = 7;
  static uint16_t fast[W * H];
  static uint16_t lvgl[W * H];
  lv_area_t frame = {X, Y, X + W - 1, Y + H - 1};

  uint32_t seed = 1;
  auto rnd = [&](int n) {
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 8) % n);
  };

  lv_disp_t* disp = lv_disp_get_default();
  ASSERT_NE(disp, nullptr);
  _lv_refr_set_disp_refreshing(disp);

  lv_draw_sw_ctx_t fast_ctx, lvgl_ctx;
  lv_draw_sw_init_ctx(disp->driver, &fast_ctx.base_draw);
  lv_draw_sw_init_ctx(disp->driver, &lvgl_ctx.base_draw);
  useFastLetters(&fast_ctx.base_draw);

  // the display itself must use them
  EXPECT_EQ(disp->driver->draw_ctx->draw_letter, fast_ctx.base_draw.draw_letter);
  EXPECT_NE(disp->driver->draw_ctx->draw_letter, lvgl_ctx.base_draw.draw_letter);

  fast_ctx.base_draw.buf = fast;
  lvgl_ctx.base_draw.buf = lvgl;
  fast_ctx.base_draw.buf_area = lvgl_ctx.base_draw.buf_area = &frame;

  lv_draw_mask_radius_param_t corners;
  lv_draw_mask_radius_init(&corners, &frame, 25, false);

  int drawn = 0;
  for (int i = 0; i < 20000; i++) {
    if (i % 50 == 0) {
      for (auto& px : fast) px = rnd(65536);
      memcpy(lvgl, fast, sizeof(fast));
    }

    lv_area_t clip = frame;
    if (rnd(2)) {
      clip.x1 = X + rnd(W);
      clip.y1 = Y + rnd(H);
      clip.x2 = clip.x1 + rnd(X + W - clip.x1);
      clip.y2 = clip.y1 + rnd(Y + H - clip.y1);
    }
    fast_ctx.base_draw.clip_area = lvgl_ctx.base_draw.clip_area = &clip;

    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = getFont(LcdFlags(rnd(FONTS_COUNT)) << 8u);
    dsc.color.full = rnd(65536);
    if (rnd(8) == 0) dsc.opa = rnd(256);
    if (rnd(8) == 0) dsc.blend_mode = LV_BLEND_MODE_ADDITIVE;

    // all of ASCII, accents, and some letters no font has
    const uint32_t letter = rnd(8) ? 32 + rnd(96) : 128 + rnd(300);
    const lv_point_t pos = {lv_coord_t(X + rnd(W + 40) - 40),
                            lv_coord_t(Y + rnd(H + 60) - 60)};
    // rounded corners cut the letters
    const int16_t mask =
        rnd(8) ? LV_MASK_ID_INV : lv_draw_mask_add(&corners, nullptr);

    uint16_t before[W * H];
    memcpy(before, fast, sizeof(fast));
    lv_draw_letter(&fast_ctx.base_draw, &dsc, &pos, letter);
    lv_draw_letter(&lvgl_ctx.base_draw, &dsc, &pos, letter);
    if (mask != LV_MASK_ID_INV) lv_draw_mask_remove_id(mask);
    ASSERT_EQ(memcmp(fast, lvgl, sizeof(fast)), 0)
        << "letter " << letter << ", number " << i;
    if (memcmp(fast, before, sizeof(fast))) drawn++;
  }
  EXPECT_GT(drawn, 5000);

  lv_draw_mask_free_param(&corners);
  _lv_refr_set_disp_refreshing(nullptr);
}

#endif
