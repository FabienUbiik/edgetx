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

#include <stdarg.h>

#include "edgetx.h"
#include "ff.h"

#include "analogs.h"
#include "switches.h"
#include "hal/adc_driver.h"
#include "hal/switch_driver.h"
#include "hal/usb_driver.h"

#include "os/timer.h"
#include "tasks/mixer_task.h"

FIL g_oLogFile __DMA;
uint8_t logDelay100ms;
static tmr10ms_t lastLogTime = 0;

// Text waiting to be written, always up to the next sector boundary of the log
// file. FatFs shares one sector buffer between all files (FF_FS_TINY): writing
// each field of a row on its own made the log and a sound or a map tile being
// read push each other out of it, several times per row.
static char logsBuffer[FF_MAX_SS] __DMA;
static UINT logsBufferLen = 0;
static bool logsWriteError = false;
// logsWrite() runs in the timer task, logsClose() mostly in the UI task
static volatile bool logsClosing = false;

// After an error, wait before the file is opened again: with a card that does
// not answer, each access blocks the timer task for 0.3 s
#define LOGS_RETRY_DELAY 500  // 5 s
static tmr10ms_t logsErrorTime = 0;
static bool logsRetryLater = false;

static void logsSetError()
{
  logsErrorTime = get_tmr10ms();
  logsRetryLater = true;
}

static void logsFlush()
{
  UINT len = logsBufferLen;
  UINT written = 0;

  logsBufferLen = 0;
  if (len > 0 &&
      (f_write(&g_oLogFile, logsBuffer, len, &written) != FR_OK ||
       written != len)) {
    logsWriteError = true;
  }
}

static void logsPuts(const char* s)
{
  UINT len = strlen(s);

  while (len > 0) {
    UINT room = FF_MAX_SS - f_tell(&g_oLogFile) % FF_MAX_SS - logsBufferLen;
    UINT count = min(len, room);
    memcpy(logsBuffer + logsBufferLen, s, count);
    logsBufferLen += count;
    s += count;
    len -= count;
    if (count == room) logsFlush();
  }
}

static void logsPrintf(const char* format, ...)
{
  char s[128];
  va_list args;
  va_start(args, format);
  vsnprintf(s, sizeof(s), format, args);
  va_end(args);
  logsPuts(s);
}

static timer_handle_t loggingTimer = TIMER_INITIALIZER;

static void loggingTimerCb(timer_handle_t* timer)
{
  (void)timer;
  if (mixerTaskRunning()) {
    DEBUG_TIMER_START(debugTimerLoggingWakeup);
    logsWrite();
    DEBUG_TIMER_STOP(debugTimerLoggingWakeup);
  }
}

void loggingTimerStart(uint32_t period)
{
  if (!timer_is_created(&loggingTimer)) {
    timer_create(&loggingTimer, loggingTimerCb, "logs", period, true);
  }

  timer_start(&loggingTimer);
}

void loggingTimerStop() { timer_stop(&loggingTimer); }

bool loggingTimerIsRunning()
{
  return timer_is_active(&loggingTimer);
}

void initLoggingTimer()
{  // called cyclically by main.cpp:perMain()
  static uint8_t logDelay100msOld = 0;

  if(!timer_is_active(&loggingTimer)) {                         // log Timer not running
    if(isFunctionActive(FUNCTION_LOGS) && logDelay100ms > 0) {  // if SF Logging is active and log rate is valid
      loggingTimerStart(logDelay100ms * 100);                   // start log timer
    }  
  } else {                                                      // log timer is already running
    if(logDelay100msOld != logDelay100ms) {                     // if log rate was changed
      logDelay100msOld = logDelay100ms;                         // memorize new log rate
      if(logDelay100ms > 0) {
        timer_set_period(&loggingTimer, logDelay100ms * 100);
      }
    }
  }
}

void writeHeader();

int getSwitchState(uint8_t swtch) {
  int value = getValue(MIXSRC_FIRST_SWITCH + swtch);
  return (value == 0) ? 0 : (value < 0) ? -1 : +1;
}

void logsInit()
{
  memset(&g_oLogFile, 0, sizeof(g_oLogFile));
  logsBufferLen = 0;
}

const char * logsOpen()
{
  if (!sdMounted())
    return STR_NO_SDCARD;

  // Determine and set log file filename
  FRESULT result;

  // /LOGS/modelnamexxxxxx_YYYY-MM-DD-HHMMSS.log
  char filename[sizeof(LOGS_PATH) + LEN_MODEL_NAME + 18 + 4 + 1];

  // check and create folder here
  char* tmp = strAppend(filename, LOGS_PATH);
  const char * error = sdCheckAndCreateDirectory(filename);
  if (error) {
    return error;
  }

  tmp = strAppend(tmp, "/");
  if (g_model.header.name[0]) {
    tmp = strAppend(tmp, sanitizeForFilename(g_model.header.name, LEN_MODEL_NAME));
  } else {
    // TODO
    uint8_t num = 1;
    tmp = strAppend(tmp, STR_MODEL);
    tmp = strAppendUnsigned(tmp, num, 2);
  }

#if defined(RTCLOCK)
  if (g_eeGeneral.oneLogPerDay)
    tmp = strAppendDate(tmp);
  else
    tmp = strAppendDate(tmp, true);
#endif

  strAppend(tmp, LOGS_EXT);

  result = f_open(&g_oLogFile, filename, FA_OPEN_ALWAYS | FA_WRITE | FA_OPEN_APPEND);
  if (result != FR_OK) {
    return SDCARD_ERROR(result);
  }

  logsBufferLen = 0;
  logsWriteError = false;

  if (f_size(&g_oLogFile) == 0) {
    writeHeader();
  }

  return nullptr;
}

void logsClose()
{
  if (g_oLogFile.obj.fs && sdMounted()) {
    logsClosing = true;
    logsFlush();
    if (f_close(&g_oLogFile) != FR_OK) {
      // close failed, forget file
      g_oLogFile.obj.fs = nullptr;
    }
    lastLogTime = 0;
    logsClosing = false;
  }

}

void writeHeader()
{
#if defined(RTCLOCK)
  logsPuts("Date,Time,");
#else
  logsPuts("Time,");
#endif

  char label[TELEM_LABEL_LEN+7];
  for (int i=0; i<MAX_TELEMETRY_SENSORS; i++) {
    if (isTelemetryFieldAvailable(i)) {
      TelemetrySensor & sensor = g_model.telemetrySensors[i];
      if (sensor.logs) {
        memset(label, 0, sizeof(label));
        strncpy(label, sensor.label, TELEM_LABEL_LEN);
        uint8_t unit = sensor.unit;
        if (unit == UNIT_CELLS ) unit = UNIT_VOLTS;
        if (UNIT_RAW < unit && unit < UNIT_FIRST_VIRTUAL) {
          strcat(label, "(");
          strncat(label, STR_VTELEMUNIT[unit], 3);
          strcat(label, ")");
        }
        strcat(label, ",");
        logsPuts(label);
      }
    }
  }

  auto n_inputs = adcGetMaxInputs(ADC_INPUT_MAIN);
  for (uint8_t i = 0; i < n_inputs; i++) {
    const char* p = analogGetCanonicalName(ADC_INPUT_MAIN, i);
    logsPuts(p);
    logsPuts(",");
  }

  n_inputs = adcGetMaxInputs(ADC_INPUT_FLEX);
  for (uint8_t i = 0; i < n_inputs; i++) {
    if (!IS_POT_AVAILABLE(i)) continue;
    const char* p = analogGetCanonicalName(ADC_INPUT_FLEX, i);
    logsPuts(p);
    logsPuts(",");
  }

  for (uint8_t i = 0; i < switchGetMaxAllSwitches(); i++) {
    if (SWITCH_EXISTS(i)) {
      char s[LEN_SWITCH_NAME + 2];
      char * temp;
      temp = getSwitchName(s, i);
      *temp++ = ',';
      *temp = '\0';
      logsPuts(s);
    }
  }
  logsPuts("LSW,");
  
  for (uint8_t channel = 0; channel < MAX_OUTPUT_CHANNELS; channel++) {
    logsPrintf("CH%d(us),", channel+1);
  }

  logsPuts("TxBat(V)\n");
}

uint32_t getLogicalSwitchesStates(uint8_t first)
{
  uint32_t result = 0;
  for (uint8_t i=0; i<32; i++) {
    result |= (getSwitch(SWSRC_FIRST_LOGICAL_SWITCH+first+i) << i);
  }
  return result;
}

void logsWrite()
{
  static const char * error_displayed = nullptr;

  if (!sdMounted() || logsClosing) {
    return;
  }

  if (isFunctionActive(FUNCTION_LOGS) && logDelay100ms > 0 && !usbPlugged()) {
    #if defined(SIMU) || !defined(RTCLOCK)
    tmr10ms_t tmr10ms = get_tmr10ms();                                        // tmr10ms works in 10ms increments
    if (lastLogTime == 0 || (tmr10ms_t)(tmr10ms - lastLogTime) >= (tmr10ms_t)(logDelay100ms*10)-1) {
      lastLogTime = tmr10ms;
    #else
    {
    #endif

      if (logsRetryLater) {
        if ((tmr10ms_t)(get_tmr10ms() - logsErrorTime) < LOGS_RETRY_DELAY) return;
        logsRetryLater = false;
      }

      bool sdCardFull = sdIsFull();

      // check if file needs to be opened
      if (!g_oLogFile.obj.fs) {
        const char *result = sdCardFull ? STR_SDCARD_FULL_EXT : logsOpen();
        if (result && !sdCardFull) logsSetError();

        // SD card is full or file open failed
        if (result) {
          if (result != error_displayed) {
            error_displayed = result;
            POPUP_WARNING_ON_UI_TASK(result, nullptr);
          }
          return;
        }
      }

      // check at every write cycle
      if (sdCardFull) {
        logsClose();  // timer is still running and code above will try to
                      // open the file again but will fail with error
                      // which will trigger the warning popup
        return;
      }

#if defined(RTCLOCK)
      {
        static struct gtm utm;
        static gtime_t lastRtcTime = 0;
        if (g_rtcTime != lastRtcTime) {
          lastRtcTime = g_rtcTime;
          gettime(&utm);
        }
        logsPrintf("%4d-%02d-%02d,%02d:%02d:%02d.%02d0,", utm.tm_year+TM_YEAR_BASE, utm.tm_mon+1, utm.tm_mday, utm.tm_hour, utm.tm_min, utm.tm_sec, g_ms100);
      }
#else
      logsPrintf("%d,", tmr10ms);
#endif

      for (int i=0; i<MAX_TELEMETRY_SENSORS; i++) {
        if (isTelemetryFieldAvailable(i)) {
          TelemetrySensor & sensor = g_model.telemetrySensors[i];
          TelemetryItem telemetryItem;
          
          if (sensor.logs) {
            if(TELEMETRY_STREAMING() && !telemetryItems[i].isOld())
              telemetryItem = telemetryItems[i];

            if (sensor.unit == UNIT_GPS) {
              if (telemetryItem.gps.longitude && telemetryItem.gps.latitude) {
                div_t qr = div((int)telemetryItem.gps.latitude, 1000000);
                if (telemetryItem.gps.latitude < 0) logsPrintf("-");
                logsPrintf("%d.%06d ", abs(qr.quot), abs(qr.rem));
                qr = div((int)telemetryItem.gps.longitude, 1000000);
                if (telemetryItem.gps.longitude < 0) logsPrintf("-");
                logsPrintf("%d.%06d,", abs(qr.quot), abs(qr.rem));
              }
              else {
                logsPrintf(",");
              }
            }
            else if (sensor.unit == UNIT_DATETIME) {
              logsPrintf("%4d-%02d-%02d %02d:%02d:%02d,", telemetryItem.datetime.year, telemetryItem.datetime.month, telemetryItem.datetime.day, telemetryItem.datetime.hour, telemetryItem.datetime.min, telemetryItem.datetime.sec);
            }
            else if (sensor.unit == UNIT_TEXT) {
              logsPrintf("\"%s\",", telemetryItem.text);
            }
            else if (sensor.prec == 2) {
              div_t qr = div((int)telemetryItem.value, 100);
              if (telemetryItem.value < 0) logsPrintf("-");
              logsPrintf("%d.%02d,", abs(qr.quot), abs(qr.rem));
            }
            else if (sensor.prec == 1) {
              div_t qr = div((int)telemetryItem.value, 10);
              if (telemetryItem.value < 0) logsPrintf("-");
              logsPrintf("%d.%d,", abs(qr.quot), abs(qr.rem));
            }
            else {
              logsPrintf("%d,", telemetryItem.value);
            }
          }
        }
      }

      auto n_inputs = adcGetMaxInputs(ADC_INPUT_MAIN);
      auto offset = adcGetInputOffset(ADC_INPUT_MAIN);

      for (uint8_t i = 0; i < n_inputs; i++) {
        logsPrintf("%d,", calibratedAnalogs[inputMappingConvertMode(offset + i)]);
      }

      n_inputs = adcGetMaxInputs(ADC_INPUT_FLEX);
      offset = adcGetInputOffset(ADC_INPUT_FLEX);

      for (uint8_t i = 0; i < n_inputs; i++) {
        if (IS_POT_AVAILABLE(i))
          logsPrintf("%d,", calibratedAnalogs[offset + i]);
      }

      for (uint8_t i = 0; i < switchGetMaxAllSwitches(); i++) {
        if (SWITCH_EXISTS(i)) {
          logsPrintf("%d,", getSwitchState(i));
        }
      }
      logsPrintf("0x%08X%08X,", getLogicalSwitchesStates(32),
               getLogicalSwitchesStates(0));

      for (uint8_t channel = 0; channel < MAX_OUTPUT_CHANNELS; channel++) {
        logsPrintf("%d,", PPM_CENTER+channelOutputs[channel]/2); // in us
      }

      div_t qr = div(g_vbat100mV, 10);
      logsPrintf("%d.%d\n", abs(qr.quot), abs(qr.rem));

      if (logsWriteError) {
        if (!error_displayed) {
          error_displayed = STR_SDCARD_ERROR;
          POPUP_WARNING_ON_UI_TASK(STR_SDCARD_ERROR, nullptr);
        }
        logsClose();
        logsSetError();
      }
    }
  }
  else {
    error_displayed = nullptr;
    logsRetryLater = false;
    logsClose();
    
    #if !defined(SIMU)
    loggingTimerStop();
    #endif
  }
}
