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

#include "draw_fill.h"

// The fast fill against LVGL's own, on the same background
class DrawFill : public testing::Test
{
 protected:
  static constexpr int W = 61;
  static constexpr int H = 23;
  // as in a partial refresh, the frame does not start at 0,0
  static constexpr int X = 5;
  static constexpr int Y = 9;

  uint16_t fast[W * H];
  uint16_t lvgl[W * H];
  lv_area_t frame = {X, Y, X + W - 1, Y + H - 1};
  lv_draw_sw_ctx_t fast_ctx;
  lv_draw_sw_ctx_t lvgl_ctx;
  uint32_t seed = 1;

  int rnd(int n)
  {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 8) % n;
  }

  void SetUp() override
  {
    lv_disp_t* disp = lv_disp_get_default();
    ASSERT_NE(disp, nullptr);
    _lv_refr_set_disp_refreshing(disp);

    lv_draw_sw_init_ctx(disp->driver, &fast_ctx.base_draw);
    lv_draw_sw_init_ctx(disp->driver, &lvgl_ctx.base_draw);
    useFastFill(&fast_ctx.base_draw);
    fast_ctx.base_draw.buf = fast;
    lvgl_ctx.base_draw.buf = lvgl;
    fast_ctx.base_draw.buf_area = lvgl_ctx.base_draw.buf_area = &frame;
  }

  void TearDown() override { _lv_refr_set_disp_refreshing(nullptr); }

  void fill(const lv_area_t& area, const lv_area_t& clip, uint16_t color,
            lv_opa_t opa, lv_opa_t* mask = nullptr,
            lv_draw_mask_res_t mask_res = LV_DRAW_MASK_RES_CHANGED,
            const lv_color_t* picture = nullptr,
            lv_blend_mode_t mode = LV_BLEND_MODE_NORMAL)
  {
    lv_draw_sw_blend_dsc_t dsc;
    memset(&dsc, 0, sizeof(dsc));
    dsc.blend_area = dsc.mask_area = &area;
    dsc.color.full = color;
    dsc.opa = opa;
    dsc.mask_buf = mask;
    dsc.mask_res = mask_res;
    dsc.src_buf = picture;
    dsc.blend_mode = mode;

    memcpy(lvgl, fast, sizeof(fast));
    fast_ctx.base_draw.clip_area = lvgl_ctx.base_draw.clip_area = &clip;
    lv_draw_sw_blend(&fast_ctx.base_draw, &dsc);
    lv_draw_sw_blend(&lvgl_ctx.base_draw, &dsc);
  }

  lv_area_t randomArea()
  {
    lv_area_t a;
    a.x1 = X + rnd(W + 10) - 10;
    a.y1 = Y + rnd(H + 10) - 10;
    a.x2 = a.x1 + rnd(W);
    a.y2 = a.y1 + rnd(H);
    return a;
  }
};

TEST_F(DrawFill, usedByTheDisplay)
{
  auto ctx = (lv_draw_sw_ctx_t*)lv_disp_get_default()->driver->draw_ctx;
  EXPECT_EQ(ctx->blend, fast_ctx.blend);
  EXPECT_NE(ctx->blend, lvgl_ctx.blend);
}

TEST_F(DrawFill, sameAsLvgl)
{
  lv_opa_t mask[W * H];
  for (auto& m : mask) m = rnd(256);
  lv_color_t picture[W * H];
  for (auto& px : picture) px.full = rnd(65536);

  for (int i = 0; i < 4000; i++) {
    // noise, or few colors as on a real screen; black has its own test
    const uint16_t a = 1 + rnd(65535), b = 1 + rnd(65535);
    const int kind = rnd(3);
    for (auto& px : fast)
      px = kind == 0 ? 1 + rnd(65535) : kind == 1 ? a : rnd(8) ? a : b;

    // most are plain rectangles; the others must still be left to LVGL
    enum { MASK, FULL_MASK, EMPTY_MASK, PICTURE, ADDITIVE };
    const int special = rnd(12);
    lv_area_t clip;
    const lv_area_t part = randomArea();
    if (rnd(2) || !_lv_area_intersect(&clip, &frame, &part)) clip = frame;
    fill(randomArea(), clip, rnd(65536), rnd(256),
         special <= EMPTY_MASK ? mask : nullptr,
         special == FULL_MASK    ? LV_DRAW_MASK_RES_FULL_COVER
         : special == EMPTY_MASK ? LV_DRAW_MASK_RES_TRANSP
                                 : LV_DRAW_MASK_RES_CHANGED,
         special == PICTURE ? picture : nullptr,
         special == ADDITIVE ? LV_BLEND_MODE_ADDITIVE : LV_BLEND_MODE_NORMAL);
    ASSERT_EQ(memcmp(fast, lvgl, sizeof(fast)), 0) << "fill " << i;
  }
}

TEST_F(DrawFill, blackIsMixedTheSameEverywhere)
{
  for (int i = 0; i < 2000; i++) {
    memset(fast, 0, sizeof(fast));
    fast[5 * W + 7] = 0xFFFF;
    fill(frame, frame, rnd(65536), 3 + rnd(249));

    for (int p = 0; p < W * H; p++) {
      if (p == 5 * W + 7) continue;
      ASSERT_EQ(fast[p], fast[0]);
      ASSERT_LE(abs((fast[p] >> 11) - (lvgl[p] >> 11)), 1);
      ASSERT_LE(abs(((fast[p] >> 5) & 63) - ((lvgl[p] >> 5) & 63)), 1);
      ASSERT_LE(abs((fast[p] & 31) - (lvgl[p] & 31)), 1);
    }
  }
}

#endif
