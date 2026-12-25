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

#include "edgetx.h"
#include "hal/rotary_encoder.h"
#include "os/time.h"

#include "LvglWrapper.h"
#include "etx_lv_theme.h"

#include "view_main.h"
#include "keyboard_base.h"
#include "tap_guard.h"

#if defined(LUA)
#include "lua/lua_event.h"
#endif

LvglWrapper* LvglWrapper::_instance = nullptr;

static lv_indev_drv_t touchDriver;
static lv_indev_drv_t keyboard_drv;
#if defined(ROTARY_ENCODER_NAVIGATION)
static lv_indev_drv_t rotaryDriver;

static lv_indev_t* rotaryDevice = nullptr;
#endif
static lv_indev_t* keyboardDevice = nullptr;
static lv_indev_t* touchDevice = nullptr;

static void reset_inactivity()
{
  inactivity.counter = 0;
  if (g_eeGeneral.backlightMode & e_backlight_mode_keys) {     
    resetBacklightTimeout();
  }
}

static lv_obj_t* get_focus_obj(lv_indev_t* indev)
{
  lv_group_t * g = indev->group;
  if(g == nullptr) return nullptr;
  return lv_group_get_focused(g);
}

static TapGuard tapGuard;

static void pictureShown()
{
#if defined(LUA)
  tapGuard.pictureShown(time_get_ms(), luaHasEvents());
#else
  tapGuard.pictureShown(time_get_ms(), false);
#endif
}

void LvglWrapper::screenChanged() { tapGuard.changed(); }

static lv_indev_data_t kb_data_backup;

static void backup_kb_data(lv_indev_data_t* data)
{
  memcpy(&kb_data_backup, data, sizeof(lv_indev_data_t));
}

static void copy_kb_data_backup(lv_indev_data_t* data)
{
  memcpy(data, &kb_data_backup, sizeof(lv_indev_data_t));
  data->continue_reading = false;
}

static bool evt_to_indev_data(event_t evt, lv_indev_data_t *data)
{
  event_t key = EVT_KEY_MASK(evt);

  switch(key) {

  case KEY_ENTER:
    data->key = LV_KEY_ENTER;
    break;

  case KEY_EXIT:
    if (evt == EVT_KEY_BREAK(KEY_EXIT)) {
      data->key = LV_KEY_ESC;
      data->state = LV_INDEV_STATE_PRESSED;
      return true;
    }
    return false;

  default:
    // abort LVGL event
    return false;
  }

  event_t flgs = evt & _MSK_KEY_FLAGS;
  if (flgs != _MSK_KEY_BREAK && flgs != _MSK_KEY_LONG_BRK) {
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }

  return true;
}

static void dispatch_kb_event(Window* w, event_t evt)
{
  if (!w) return;

  event_t key = EVT_KEY_MASK(evt);
  if (evt == EVT_KEY_BREAK(KEY_ENTER)) {
    w->onClicked();
  } else if (evt == EVT_KEY_BREAK(KEY_EXIT)) {
    w->onCancel();
  } else if (key != KEY_ENTER) {
    w->onEvent(evt);
  } else if (evt == EVT_KEY_LONG(KEY_ENTER)) {
    lv_event_send(w->getLvObj(), LV_EVENT_LONG_PRESSED, nullptr);
  }
}

// True when the encoder has moved and LVGL does not know it yet
static bool rotaryMoved();

static event_t nextKeyEvent(bool& more)
{
  // Release to send after a press that was given back
  static event_t tapRelease = 0;
  // The current press of ENTER is not given to the UI
  static bool ignored = false;

  if (tapRelease) {
    event_t evt = tapRelease;
    tapRelease = 0;
    tapGuard.gaveBack();
    return evt;
  }

  uint32_t age;
  event_t evt = getEvent(&age);
  if (!evt) return 0;

  // Only ENTER needs its press: the other keys act when released
  if (IS_KEY_EVENT(evt) && EVT_KEY_MASK(evt) == KEY_ENTER) {
    uint32_t now = time_get_ms();
    event_t flags = evt & _MSK_KEY_FLAGS;

    if (flags != _MSK_KEY_BREAK && flags != _MSK_KEY_LONG_BRK) {
      if (age) ignored = !tapGuard.allowsPress(age, now);
      if (ignored) return 0;
    } else {
      bool ignore = ignored && !age;
      ignored = false;
      if (ignore) return 0;

      // Without focus the release alone is enough. LVGL reads the encoder after
      // the keys: do not press what was selected before it moved.
      if (flags == _MSK_KEY_BREAK && age && get_focus_obj(keyboardDevice) &&
          !rotaryMoved() && tapGuard.allowsTap(age, now)) {
        tapRelease = evt;
        more = true;
        tapGuard.gaveBack();
        return EVT_KEY_FIRST(KEY_ENTER);
      }
    }
  }

  tapGuard.changed();
  return evt;
}

static void keyboardDriverRead(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
  data->key = 0;

  event_t evt = nextKeyEvent(data->continue_reading);
  if (evt) {
    if ((evt & _MSK_KEY_FLAGS) == _MSK_KEY_LONG_BRK) {
      data->state = LV_INDEV_STATE_RELEASED;
      backup_kb_data(data);
      return;
    }

    if(evt == EVT_KEY_FIRST(KEY_PAGEUP) ||
       evt == EVT_KEY_FIRST(KEY_PAGEDN) ||
       evt == EVT_KEY_FIRST(KEY_ENTER) ||
       evt == EVT_KEY_FIRST(KEY_MODEL) ||
       evt == EVT_KEY_FIRST(KEY_EXIT) ||
       evt == EVT_KEY_FIRST(KEY_TELE) ||
       evt == EVT_KEY_FIRST(KEY_SYS)) {
      // generate acoustic/haptic feedback if radio settings allow
      audioKeyPress();
    }

    // no focused item ?
    auto obj = get_focus_obj(keyboardDevice);
    if (!obj) {
      auto w = Layer::back();
      dispatch_kb_event(w, evt);
      backup_kb_data(data);
      return;
    }

    // not an LVGL key ?
    bool is_lvgl_evt = evt_to_indev_data(evt, data);
    if (!is_lvgl_evt) {
      auto w = (Window*)lv_obj_get_user_data(obj);
      // If no window, check for keyboard window
      if (!w) w = Keyboard::keyboardWindow();
      dispatch_kb_event(w, evt);
      return;
    }

    backup_kb_data(data);
    return;
  }

  // no event: send a copy of the last one
  copy_kb_data_backup(data);

  // simulate EXIT release: necessary to map
  // EVT_KEY_BREAK(KEY_EXIT) to LV_EVENT_CANCEL
  if (data->key == LV_KEY_ESC && data->state == LV_INDEV_STATE_PRESSED) {
    data->state = LV_INDEV_STATE_RELEASED;
    backup_kb_data(data);
  }
}

// The last touch, and when the UI has noticed it
static struct {
  uint32_t start;
  uint32_t end;
  uint32_t startRead;
  uint32_t endRead;
  bool late;       // it was over when it was read
  bool sawScreen;  // it would have counted if it had been
  bool merged;     // another one began before its release was read
} touch;

uint32_t LvglWrapper::getTouchDuration(uint32_t limit)
{
  uint32_t real = touch.end - touch.start;
  if (touch.late) return real;

  // It used to be one long touch with the one that came after it
  if (touch.merged && !touch.sawScreen) return limit + 1;

  uint32_t read = touch.endRead - touch.startRead;
  if (read > limit && real <= limit) {
    // It only seemed too long because the UI is slow. As for the presses that
    // are given back, pressing again on a frozen screen must not do more.
    if (!touch.sawScreen) return read;
    tapGuard.gaveBack();
  }
  return min(real, read);
}

extern "C" void touchDriverRead(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
#if defined(HARDWARE_TOUCH)
  static lv_indev_data_t touch_data_backup;
  // The current touch is not given to the UI
  static bool ignored = false;

  if(!touchPanelEventOccured()) {
    memcpy(data, &touch_data_backup, sizeof(lv_indev_data_t));
    return;
  }

  TouchState st = touchPanelRead();
  bool touched = (st.event == TE_DOWN || st.event == TE_SLIDE);
  bool ignore = ignored;
  if (!touched) ignored = false;

  // no touch input if backlight is disabled
  if (!isBacklightEnabled()) {
    reset_inactivity();
    tapGuard.changed();
    // assume press and wait for release
    data->state = LV_INDEV_STATE_PRESSED;
    lv_indev_wait_release(touchDevice);
    return;
  }

  // no touch input if special function is used
  if (isFunctionActive(FUNCTION_DISABLE_TOUCH)) {
    lv_indev_reset(touchDevice, nullptr);
    return;
  }

  bool wasTouched = (touch_data_backup.state == LV_INDEV_STATE_PRESSED);
  // The touch may be older than this pass of the UI task
  uint32_t now = time_get_ms();
  uint32_t time = st.time ? st.time : now;

  if (touched && !wasTouched && !ignored) {
    uint32_t age = now - time;
    bool sawScreen = tapGuard.allowsTap(age, now);
    ignore = !(st.late ? sawScreen : tapGuard.allowsPress(age, now));
    ignored = ignore;
    if (!ignore) touch = {time, time, now, now, st.late, sawScreen, false};
  }

  if (ignore) {
    memcpy(data, &touch_data_backup, sizeof(lv_indev_data_t));
    // do not miss the touch that comes after it
    data->continue_reading = st.late;
    return;
  }

  if (touched) {
    if (!wasTouched && st.late)
      tapGuard.gaveBack();
    else
      tapGuard.changed();
  } else if (wasTouched) {
    touch.end = time;
    touch.endRead = now;
    touch.merged = st.late;
    // Read one by one, several touches were one
    if (touch.late || st.late)
      tapGuard.gaveBack();
    else
      tapGuard.changed();
  }

  if(st.event == TE_NONE) {
    TRACE("TE_NONE");
  } else {
    if(st.event == TE_DOWN || st.event == TE_SLIDE) {
      TRACE("TE_PRESSED");
      data->state = LV_INDEV_STATE_PRESSED;
    } else {
      TRACE("TE_RELEASED");
      data->state = LV_INDEV_STATE_RELEASED;
    }
    data->point.x = st.x;
    data->point.y = st.y;
  }

  static bool onebeep=true; // TODO... This probably needs to be fixed in the driver it's sending two events
  if (st.event == TE_DOWN) { // on first touch (same logic as key down)
      reset_inactivity();    // reset activity counter
      if(onebeep)
        audioKeyPress();       // provide acoustic and/or haptic feedback if requested in settings
      onebeep = false;
  } else {
    onebeep = true;
  }

  memcpy(&touch_data_backup, data, sizeof(lv_indev_data_t));

  // the release of a press that is over follows at once
  data->continue_reading = touched && st.late;
#endif
}

#if defined(USE_HATS_AS_KEYS)

int16_t getEmuRotaryData();

static void rotaryDriverRead(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
  int16_t diff = getEmuRotaryData();

  if(diff != 0) {
    reset_inactivity();
    audioKeyPress();
    tapGuard.changed();

    data->enc_diff = diff;
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

// Reading it would clear it: never give a press back
static bool rotaryMoved() { return true; }

// libopenui_depends.h
int8_t rotaryEncoderGetAccel() { return 0; }

#elif defined(ROTARY_ENCODER_NAVIGATION)
extern volatile uint32_t rotencDt;
static int8_t _rotary_enc_accel = 0;
static rotenc_t _rotary_pos = 0;

static bool rotaryMoved() { return rotaryEncoderGetValue() != _rotary_pos; }

static void rotaryDriverRead(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
  static int8_t prevDir = 0;
  static uint32_t lastDt = 0;

  rotenc_t newPos = rotaryEncoderGetValue();
  rotenc_t diff = newPos - _rotary_pos;

  data->enc_diff = (int16_t)diff;
  data->state = LV_INDEV_STATE_RELEASED;

  if (diff != 0) {
    _rotary_pos = newPos;
    reset_inactivity();
    tapGuard.changed();

    int8_t dir = 0;
    if (diff < 0) dir = -1;
    else if (diff > 0) dir = 1;

    if (dir == prevDir) {
      auto dt = rotencDt - lastDt;
      dt = max(dt, (uint32_t)1);

      auto dx_dt = (diff * diff * 50) / dt;
      dx_dt = min(dx_dt, (uint32_t)100);

      _rotary_enc_accel = (int8_t)dx_dt;
    } else {
      _rotary_enc_accel = 0;
    }

    prevDir = dir;
    lastDt = rotencDt;
  }
}

int8_t rotaryEncoderGetAccel() { return _rotary_enc_accel; }

#else // !defined(ROTARY_ENCODER_NAVIGATION)

static bool rotaryMoved() { return false; }

int8_t rotaryEncoderGetAccel() { return 0; }

#endif // defined(ROTARY_ENCODER_NAVIGATION)

static void init_lvgl_drivers()
{
  // Register the driver and save the created display object
  lcdInitDisplayDriver();
 
  // Register the driver in LVGL and save the created input device object
  lv_indev_drv_init(&touchDriver);          /*Basic initialization*/
  touchDriver.type = LV_INDEV_TYPE_POINTER; /*See below.*/
  touchDriver.read_cb = touchDriverRead;      /*See below.*/
  touchDevice = lv_indev_drv_register(&touchDriver);

#if defined(ROTARY_ENCODER_NAVIGATION)
  lv_indev_drv_init(&rotaryDriver);
  rotaryDriver.type = LV_INDEV_TYPE_ENCODER;
  rotaryDriver.read_cb = rotaryDriverRead;
  rotaryDevice = lv_indev_drv_register(&rotaryDriver);
#endif

  lv_indev_drv_init(&keyboard_drv);
  keyboard_drv.type = LV_INDEV_TYPE_KEYPAD;
  keyboard_drv.read_cb = keyboardDriverRead;
  keyboardDevice = lv_indev_drv_register(&keyboard_drv);
}

void initLvglTheme()
{
  static lv_theme_t theme;

  /* Initialize the ETX theme */
  theme.disp = NULL;
  theme.color_primary = lv_palette_main(LV_PALETTE_BLUE);
  theme.color_secondary = lv_palette_main(LV_PALETTE_RED);
  theme.font_small = LV_FONT_DEFAULT;
  theme.font_normal = LV_FONT_DEFAULT;
  theme.font_large = LV_FONT_DEFAULT;
  theme.flags = 0;

  /* Assign the theme to the current display*/
  lv_disp_set_theme(NULL, &theme);
}

LvglWrapper::LvglWrapper()
{
  init_lvgl_drivers();

  extern void lv_stb_init();
  lv_stb_init();

  // Create main window and load that screen
  auto window = MainWindow::instance();
  window->setActiveScreen();
}

LvglWrapper* LvglWrapper::instance()
{
  if (!_instance) _instance = new LvglWrapper();
  return _instance;
}

void LvglWrapper::run()
{
#if defined(SIMU)
  static uint32_t last_tick = 0;
  uint32_t tick = time_get_ms();
  lv_tick_inc(tick - last_tick);
  last_tick = tick;
#endif
  lv_timer_handler();
  pictureShown();
}

void LvglWrapper::runNested()
{
  // Manual refresh
  lv_refr_now(nullptr);
  pictureShown();
  pollInputs();
}

void LvglWrapper::pollInputs()
{
  lv_indev_t* indev = nullptr;
  while((indev = lv_indev_get_next(indev)) != nullptr) {
    lv_indev_read_timer_cb(indev->driver->read_timer);
  }
}
