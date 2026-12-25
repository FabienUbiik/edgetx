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
#include "draw_letter.h"

#include <lvgl/src/draw/sw/lv_draw_sw.h>
#include <stdint.h>

#if LV_COLOR_DEPTH != 16
#error "Made for 16 bit colors"
#endif

// Eight pixels of a letter, read at once
typedef uint32_t __attribute__((may_alias)) ink_word_t;

// lv_color_mix() with 16 bit colors: both pixels are spread over 32 bits, to
// mix red, green and blue in one go
static constexpr uint32_t SPREAD = 0x07E0F81F;

static inline uint32_t spread(uint32_t pixel)
{
  return (pixel | (pixel << 16)) & SPREAD;
}

// Draws the part of a letter inside the frame. "ink" is the bitmap of the
// letter: 4 bits a pixel, the first one on top, no padding between the rows.
static void drawInk(uint16_t* row, lv_coord_t w, lv_coord_t h,
                    lv_coord_t stride, const uint8_t* ink, uint32_t first,
                    uint32_t box_w, uint16_t color)
{
  const uint32_t fg = spread(color);

  for (; h > 0; h--, row += stride, first += box_w) {
    const uint8_t* src = ink + (first >> 1);
    uint16_t* px = row;
    uint16_t* const end = row + w;

    uint32_t bits = 0;  // pixels read but not drawn yet, the next one on top
    uint32_t count = 0;
    if (first & 1) {
      bits = (uint32_t)*src++ << 28;
      count = 1;
    }

    while (px < end) {
      if (count == 0) {
        if (end - px >= 8 && ((uintptr_t)src & 3) == 0) {
          bits = *(const ink_word_t*)src;
          src += 4;
          if (bits == 0) {
            px += 8;
            continue;
          }
          bits = __builtin_bswap32(bits);
          count = 8;
        } else {
          bits = (uint32_t)*src++ << 24;
          if (bits == 0) {
            px += 2;
            continue;
          }
          count = 2;
        }
      }

      const uint32_t level = bits >> 28;
      bits <<= 4;
      count--;

      if (level == 15) {
        *px = color;
      } else if (level) {
        const uint32_t ratio = (level * 17 + 4) >> 3;
        const uint32_t bg = spread(*px);
        const uint32_t mix = ((((fg - bg) * ratio) >> 5) + bg) & SPREAD;
        *px = (mix >> 16) | mix;
      }
      px++;
    }
  }
}

static bool drawPlainLetter(lv_draw_ctx_t* draw_ctx,
                            const lv_draw_label_dsc_t* dsc,
                            const lv_point_t* pos, uint32_t letter)
{
  const lv_disp_drv_t* drv = _lv_refr_get_disp_refreshing()->driver;
  if (dsc->opa < LV_OPA_MAX || dsc->blend_mode != LV_BLEND_MODE_NORMAL ||
      drv->set_px_cb || drv->screen_transp || !drv->antialiasing)
    return false;

  // LVGL also has to warn about unknown letters
  lv_font_glyph_dsc_t g;
  if (!lv_font_get_glyph_dsc(dsc->font, &g, letter, '\0')) return false;
  if (g.bpp != 4 || g.resolved_font->subpx) return false;
  if (g.box_w == 0 || g.box_h == 0) return true;

  lv_area_t box;
  box.x1 = pos->x + g.ofs_x;
  box.y1 = pos->y + (dsc->font->line_height - dsc->font->base_line) - g.box_h -
           g.ofs_y;
  box.x2 = box.x1 + g.box_w - 1;
  box.y2 = box.y1 + g.box_h - 1;

  lv_area_t area;
  if (!_lv_area_intersect(&area, &box, draw_ctx->clip_area)) return true;
#if LV_DRAW_COMPLEX
  if (lv_draw_mask_is_any(&box)) return false;
#endif

  const uint8_t* ink = lv_font_get_glyph_bitmap(g.resolved_font, letter);
  if (!ink) return false;

  if (draw_ctx->wait_for_finish) draw_ctx->wait_for_finish(draw_ctx);

  const lv_area_t* buf_area = draw_ctx->buf_area;
  const lv_coord_t stride = lv_area_get_width(buf_area);
  uint16_t* row = (uint16_t*)draw_ctx->buf +
                  (int32_t)stride * (area.y1 - buf_area->y1) +
                  (area.x1 - buf_area->x1);
  const uint32_t first =
      (uint32_t)(area.y1 - box.y1) * g.box_w + (area.x1 - box.x1);

  drawInk(row, lv_area_get_width(&area), lv_area_get_height(&area), stride, ink,
          first, g.box_w, dsc->color.full);
  return true;
}

static void drawLetter(lv_draw_ctx_t* draw_ctx, const lv_draw_label_dsc_t* dsc,
                       const lv_point_t* pos, uint32_t letter)
{
  if (!drawPlainLetter(draw_ctx, dsc, pos, letter))
    lv_draw_sw_letter(draw_ctx, dsc, pos, letter);
}

void useFastLetters(lv_draw_ctx_t* draw_ctx)
{
  draw_ctx->draw_letter = drawLetter;
}
