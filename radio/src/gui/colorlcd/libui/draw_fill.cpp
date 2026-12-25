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
#include "draw_fill.h"

#include <lvgl/src/draw/sw/lv_draw_sw.h>
#include <stdint.h>

#if LV_COLOR_DEPTH != 16
#error "Two pixels a word: made for 16 bit colors"
#endif

// Two pixels, read and written at once
typedef uint32_t __attribute__((may_alias)) pixel_pair_t;

// Does the same as fill_normal() in lv_draw_sw_blend.c, to the last bit, but
// for black: LVGL rounds the black pixels before the first other color in
// another way than those after it, by one level at most. Here they are the same.
static void fillSeeThrough(uint16_t* row, lv_coord_t w, lv_coord_t h,
                           lv_coord_t stride, lv_color_t color, lv_opa_t opa)
{
#if LV_COLOR_MIX_ROUND_OFS == 0
  // The rounding of lv_color_mix() with 16 bit colors
  opa = (((uint32_t)opa + 4) >> 3) << 3;
#endif

  uint16_t premult[3];
  lv_color_premult(color, opa, premult);
  const lv_opa_t opa_inv = 255 - opa;

  auto mix = [&](uint32_t pixel) -> uint32_t {
    lv_color_t background;
    background.full = pixel;
    return lv_color_mix_premult(premult, background, opa_inv).full;
  };
  auto mix2 = [&](uint32_t pair) -> uint32_t {
    return mix(pair & 0xFFFF) | (mix(pair >> 16) << 16);
  };

  // Most backgrounds are plain: a pair is nearly always the same as the one
  // before, and comparing is far cheaper than mixing
  uint32_t last = 0;
  uint32_t last_mix = mix2(last);

  for (; h > 0; h--, row += stride) {
    uint16_t* px = row;
    uint16_t* const end = row + w;

    // odd first pixel: the pairs are always 32 bit aligned
    if (((uintptr_t)px & 2) && px < end) {
      *px = mix(*px);
      px++;
    }

    for (; end - px >= 2; px += 2) {
      auto pair = (pixel_pair_t*)px;
      const uint32_t background = *pair;
      if (background != last) {
        last = background;
        last_mix = mix2(background);
      }
      *pair = last_mix;
    }

    if (px < end) *px = mix(*px);
  }
}

static void blend(lv_draw_ctx_t* draw_ctx, const lv_draw_sw_blend_dsc_t* dsc)
{
  const bool masked =
      dsc->mask_buf && dsc->mask_res != LV_DRAW_MASK_RES_FULL_COVER;
  const lv_disp_drv_t* drv = _lv_refr_get_disp_refreshing()->driver;

  // An opacity above 251 is rounded to 256, and has no place in 8 bits: LVGL
  // has its own way with it
  if (dsc->src_buf || masked || dsc->opa > 251 ||
      dsc->blend_mode != LV_BLEND_MODE_NORMAL || drv->set_px_cb ||
      drv->screen_transp) {
    lv_draw_sw_blend_basic(draw_ctx, dsc);
    return;
  }

  lv_area_t area;
  if (!_lv_area_intersect(&area, dsc->blend_area, draw_ctx->clip_area)) return;

  const lv_area_t* buf_area = draw_ctx->buf_area;
  const lv_coord_t stride = lv_area_get_width(buf_area);
  uint16_t* row = (uint16_t*)draw_ctx->buf +
                  (int32_t)stride * (area.y1 - buf_area->y1) +
                  (area.x1 - buf_area->x1);

  fillSeeThrough(row, lv_area_get_width(&area), lv_area_get_height(&area),
                 stride, dsc->color, dsc->opa);
}

void useFastFill(lv_draw_ctx_t* draw_ctx)
{
  ((lv_draw_sw_ctx_t*)draw_ctx)->blend = blend;
}
