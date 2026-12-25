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

#include <math.h>
#include "gtests.h"

#if defined(LUA)

#include "edgetx.h"
#include "lua/lua_states.h"

#include <filesystem>

#define MIXSRC_THR     (MIXSRC_FIRST_STICK + inputMappingGetThrottle())
#define MIXSRC_TRIMTHR (MIXSRC_FIRST_TRIM + inputMappingGetThrottle())

::testing::AssertionResult __luaExecStr(const char * str)
{
  extern lua_State * lsScripts;
  if (!lsScripts) { luaInitMainState(); luaInit(); }
  if (!lsScripts) return ::testing::AssertionFailure() << "No Lua state!";
  if (luaL_dostring(lsScripts, str)) {
    return ::testing::AssertionFailure() << "lua error: " << lua_tostring(lsScripts, -1);
  }
  return ::testing::AssertionSuccess();
}

#define luaExecStr(test)  EXPECT_TRUE(__luaExecStr(test))

TEST(Lua, testSetModelInfo)
{
  luaExecStr("info = model.getInfo()");
  // luaExecStr("print('model name: '..info.name..' id: '..info.id)");
  luaExecStr("info.name = 'modelA'");
  luaExecStr("model.setInfo(info)");
  // luaExecStr("print('model name: '..info.name..' id: '..info.id)");
  EXPECT_STRNEQ("modelA", g_model.header.name);

  luaExecStr("info.name = 'Model 1'");
  luaExecStr("model.setInfo(info)");
  // luaExecStr("print('model name: '..info.name..' id: '..info.id)");
  EXPECT_STRNEQ("Model 1", g_model.header.name);
}

TEST(Lua, testPanicProtection)
{
  bool passed = false;
  PROTECT_LUA() {
    PROTECT_LUA() {
      // simulate panic
      longjmp(global_lj->b, 1);
    }
    else {
      // we should come here
      passed = true;
    }
    UNPROTECT_LUA();
  }
  else {
    // and not here
    // TRACE("testLuaProtection: test 1 FAILED");
    FAIL() << "Failed test 1";
  }
  UNPROTECT_LUA()

  EXPECT_EQ(passed, true);

  passed = false;

  PROTECT_LUA() {
    PROTECT_LUA() {
      int a = 5;
      UNUSED(a);
    }
    else {
      // we should not come here
      // TRACE("testLuaProtection: test 2 FAILED");
      FAIL() << "Failed test 2";
    }
    UNPROTECT_LUA()
    // simulate panic
    longjmp(global_lj->b, 1);
  }
  else {
    // we should come here
    passed = true;
  }
  UNPROTECT_LUA()

  EXPECT_EQ(passed, true);
}

TEST(Lua, testModelInputs)
{
  MODEL_RESET();
  luaExecStr("noInputs = model.getInputsCount(0)");
  luaExecStr("if noInputs > 0 then error('getInputsCount()') end");

  // add one line on Input4
#if defined(SURFACE_RADIO)
  luaExecStr("model.insertInput(3, 0, {name='test1', source=MIXSRC_TH, weight=56, offset=3, switch=2})");
#else
  luaExecStr("model.insertInput(3, 0, {name='test1', source=MIXSRC_Thr, weight=56, offset=3, switch=2})");
#endif
  EXPECT_EQ(3u, g_model.expoData[0].chn);
  EXPECT_STRNEQ("test1", g_model.expoData[0].name);
  EXPECT_EQ(MIXSRC_THR, g_model.expoData[0].srcRaw);
  EXPECT_EQ(56u, g_model.expoData[0].weight);
  EXPECT_EQ(3u, g_model.expoData[0].offset);
  EXPECT_EQ(2, g_model.expoData[0].swtch);

  // add another one before existing line on Input4
#if defined(SURFACE_RADIO)
  luaExecStr("model.insertInput(3, 0, {name='test2', source=MIXSRC_ST, weight=-56})");
#else
  luaExecStr("model.insertInput(3, 0, {name='test2', source=MIXSRC_Rud, weight=-56})");
#endif
  EXPECT_EQ(3u, g_model.expoData[0].chn);
  EXPECT_STRNEQ("test2", g_model.expoData[0].name);
  EXPECT_EQ((short int)MIXSRC_FIRST_STICK, g_model.expoData[0].srcRaw);
  SourceNumVal v;
  v.rawValue = g_model.expoData[0].weight;
  EXPECT_EQ(-56, v.value);
  EXPECT_EQ(0u, g_model.expoData[0].offset);
  EXPECT_EQ(0, g_model.expoData[0].swtch);

  EXPECT_EQ(3u, g_model.expoData[1].chn);
  EXPECT_STRNEQ("test1", g_model.expoData[1].name);
  EXPECT_EQ(MIXSRC_THR, g_model.expoData[1].srcRaw);
  EXPECT_EQ(56u, g_model.expoData[1].weight);
  EXPECT_EQ(3u, g_model.expoData[1].offset);
  EXPECT_EQ(2, g_model.expoData[1].swtch);


  // add another line after existing lines on Input4
#if defined(SURFACE_RADIO)
  luaExecStr("model.insertInput(3, model.getInputsCount(3), {name='test3', source=MIXSRC_TH, weight=100})");
#else
  luaExecStr("model.insertInput(3, model.getInputsCount(3), {name='test3', source=MIXSRC_Ail, weight=100})");
#endif
  EXPECT_EQ(3u, g_model.expoData[0].chn);
  EXPECT_STRNEQ("test2", g_model.expoData[0].name);
  EXPECT_EQ(MIXSRC_FIRST_STICK, g_model.expoData[0].srcRaw);
  v.rawValue = g_model.expoData[0].weight;
  EXPECT_EQ(-56, v.value);
  EXPECT_EQ(0u, g_model.expoData[0].offset);
  EXPECT_EQ(0, g_model.expoData[0].swtch);

  EXPECT_EQ(3u, g_model.expoData[1].chn);
  EXPECT_STRNEQ("test1", g_model.expoData[1].name);
  EXPECT_EQ(MIXSRC_THR, g_model.expoData[1].srcRaw);
  EXPECT_EQ(56u, g_model.expoData[1].weight);
  EXPECT_EQ(3u, g_model.expoData[1].offset);
  EXPECT_EQ(2, g_model.expoData[1].swtch);

  EXPECT_EQ(3u, g_model.expoData[2].chn);
  EXPECT_STRNEQ("test3", g_model.expoData[2].name);
#if defined(SURFACE_RADIO)
  EXPECT_EQ(MIXSRC_THR, g_model.expoData[2].srcRaw);
#else
  EXPECT_EQ(MIXSRC_LAST_STICK, g_model.expoData[2].srcRaw);
#endif
  EXPECT_EQ(100u, g_model.expoData[2].weight);
  EXPECT_EQ(0u, g_model.expoData[2].offset);
  EXPECT_EQ(0, g_model.expoData[2].swtch);

  // verify number of lines for Input4
  luaExecStr("noInputs = model.getInputsCount(3)");
  luaExecStr("if noInputs ~= 3 then error('getInputsCount()') end");
}

TEST(Lua, Switches)
{
  luaExecStr("if MIXSRC_SA == nil then error('failed') end");
  luaExecStr("if MIXSRC_SB == nil then error('failed') end");
#if defined(SURFACE_RADIO)
  luaExecStr("if getSwitchIndex('St-') == nil then error('failed') end");
#else
  luaExecStr("if getSwitchIndex('Rud-') == nil then error('failed') end");
#endif
}

TEST(Lua, getSwitchInfo)
{
  RADIO_RESET();
  MODEL_RESET();
  char name[32];
  char lua[256];

  // Unconfigured switches still return a table, with type SWITCH_NONE
  int unconfigured = -1;
  for (int i = 0; i < switchGetMaxAllSwitches(); i++) {
    if (!switchIsCustomSwitch(i)) {
      g_eeGeneral.switchSetType(i, SWITCH_NONE);
      unconfigured = i;
      break;
    }
  }

  for (int i = 0; i < switchGetMaxAllSwitches(); i++) {
    getSwitchName(name, i);
    snprintf(lua, sizeof(lua),
             "local info = getSwitchInfo(%d)\n"
             "if info == nil then error('nil') end\n"
             "if info.name ~= '%s' then error('name ' .. info.name) end\n"
             "if info.type ~= %d then error('type ' .. info.type) end\n"
             "if info.isCustomisableSwitch ~= %s then error('custom') end",
             MIXSRC_FIRST_SWITCH + i, name, g_model.getSwitchType(i),
             switchIsCustomSwitch(i) ? "true" : "false");
    EXPECT_TRUE(__luaExecStr(lua)) << "switch " << i << " (" << name << ")";
  }

  if (unconfigured >= 0) {
    EXPECT_EQ(SWITCH_NONE, g_model.getSwitchType(unconfigured));
  }

  RADIO_RESET();
}

TEST(Lua, getFieldInfoSwitches)
{
  RADIO_RESET();
  MODEL_RESET();
  char lower[8];
  char lua[512];

  for (int i = 0; i < switchGetMaxAllSwitches(); i++) {
    const char* name = switchGetDefaultName(i);
    size_t len = strlen(name);
    for (size_t n = 0; n <= len && n < sizeof(lower); n++)
      lower[n] = tolower(name[n]);

    // The lower case name can belong to another field first, e.g. the 'sl'
    // slider on T22, but must never find a different switch
    snprintf(lua, sizeof(lua),
             "local id = %d\n"
             "local first, last = %d, %d\n"
             "local info = getFieldInfo('%s')\n"
             "if info == nil or info.id ~= id then error('upper') end\n"
             "info = getFieldInfo('%s')\n"
             "if info == nil then error('lower') end\n"
             "if info.id ~= id and info.id >= first and info.id <= last then\n"
             "  error('lower finds switch ' .. info.id)\n"
             "end\n"
             "info = getFieldInfo(id)\n"
             "if info == nil or info.name ~= '%s' then error('by id') end",
             MIXSRC_FIRST_SWITCH + i, MIXSRC_FIRST_SWITCH,
             MIXSRC_FIRST_SWITCH + switchGetMaxAllSwitches() - 1, name, lower,
             name);
    EXPECT_TRUE(__luaExecStr(lua)) << "switch " << i << " (" << name << ")";
  }
}

TEST(Lua, getFieldInfoSensorBeforeSwitch)
{
  RADIO_RESET();
  MODEL_RESET();
  char lower[TELEM_LABEL_LEN + 1] = {};
  char lua[256];

  // A switch only found by its lower case default name, e.g. 'sw1'
  for (int i = 0; i < switchGetMaxAllSwitches(); i++) {
    const char* name = switchGetDefaultName(i);
    size_t len = strlen(name);
    if (len > 2 && len <= TELEM_LABEL_LEN) {
      for (size_t n = 0; n < len; n++) lower[n] = tolower(name[n]);
      break;
    }
  }
  if (!lower[0]) return;  // no such switch on this target

  // A sensor with the same name is still found first
  strncpy(g_model.telemetrySensors[0].label, lower, TELEM_LABEL_LEN);
  snprintf(lua, sizeof(lua),
           "local info = getFieldInfo('%s')\n"
           "if info == nil or info.id ~= %d then error('not sensor') end",
           lower, MIXSRC_FIRST_TELEM);
  EXPECT_TRUE(__luaExecStr(lua)) << lower;
  MODEL_RESET();
}

TEST(Lua, getSwitchInfoOutOfRange)
{
  RADIO_RESET();
  MODEL_RESET();
  char lua[128];

  for (int src : {MIXSRC_FIRST_SWITCH - 1, MIXSRC_FIRST_SWITCH - 1000,
                  MIXSRC_FIRST_SWITCH + MAX_SWITCHES,
                  MIXSRC_FIRST_SWITCH + SWSRC_COUNT - 1, -100000, 100000}) {
    snprintf(lua, sizeof(lua),
             "if getSwitchInfo(%d) ~= nil then error('not nil') end", src);
    EXPECT_TRUE(__luaExecStr(lua)) << "source " << src;
  }
}

TEST(Lua, testFloatIntegerEquality)
{
  // 0.5 is not an integer, so it must not equal 0 (regression #7587)
  // both directions asserted explicitly so the intent is obvious at a glance
  luaExecStr("if 0.5 == 0 then error('0.5 == 0') end");
  luaExecStr("if not (0.5 ~= 0) then error('0.5 ~= 0') end");
  luaExecStr("if 0.50 == 0 then error('0.50 == 0') end");
  luaExecStr("if not (0.50 ~= 0) then error('0.50 ~= 0') end");
  luaExecStr("if 0.50 == 0.0 then error('0.50 == 0.0') end");
  // ... even when the value comes from a variable, as in the reported issue
  luaExecStr("local v = 0.50; if v == 0 then error('v == 0') end");
  luaExecStr("local v = 0.50; if not (v ~= 0) then error('v ~= 0') end");
  // negative non-integral floats must not equal integers either
  luaExecStr("if -0.5 == 0 then error('-0.5 == 0') end");
  luaExecStr("if not (-0.5 ~= 0) then error('-0.5 ~= 0') end");
  luaExecStr("if not (-0.5 < 0) then error('-0.5 < 0') end");
  luaExecStr("if -0.5 > 0 then error('-0.5 > 0') end");
  // integral floats still compare equal to their integer counterpart
  luaExecStr("if 1.0 ~= 1 then error('1.0 ~= 1') end");
  luaExecStr("if 0.0 ~= 0 then error('0.0 ~= 0') end");
  luaExecStr("if -1.0 ~= -1 then error('-1.0 ~= -1') end");
  // order comparisons on the same values must remain consistent
  luaExecStr("if not (0.5 >= 0) then error('0.5 >= 0') end");
  luaExecStr("if 0.5 <= 0 then error('0.5 <= 0') end");
  luaExecStr("if not (0.5 > 0) then error('0.5 > 0') end");
  luaExecStr("if 0.5 < 0 then error('0.5 < 0') end");
  luaExecStr("if not (0.50 >= 0) then error('0.50 >= 0') end");
  luaExecStr("if 0.50 <= 0 then error('0.50 <= 0') end");
  luaExecStr("if not (1.0 >= 1) then error('1.0 >= 1') end");
  luaExecStr("if not (1.0 <= 1) then error('1.0 <= 1') end");
  luaExecStr("if not (0.0 >= 0) then error('0.0 >= 0') end");
  luaExecStr("if not (0.0 <= 0) then error('0.0 <= 0') end");
  // mixed arithmetic must still yield floats; the fix only affects equality
  luaExecStr("if math.type(0.5 + 0) ~= 'float' then error('0.5 + 0') end");
  luaExecStr("if math.type(1.0 + 1) ~= 'float' then error('1.0 + 1') end");
  luaExecStr("if math.type(1 / 2) ~= 'float' then error('1 / 2') end");
  luaExecStr("if math.type(7.5 % 2) ~= 'float' then error('7.5 % 2') end");
  luaExecStr("if math.type(0.5 * 2) ~= 'float' then error('0.5 * 2') end");
}

TEST(Lua, testLegacyNames)
{
  MODEL_RESET();
#if defined(SURFACE_RADIO)
  for (uint8_t i = 0; i < 2; i ++)
    anaSetFiltered(i, -1024);
  luaExecStr("value = getValue('thr')");
  luaExecStr("if value ~= -1024 then error('th not defined in Legacy') end");
  luaExecStr("value = getValue('ste')");
  luaExecStr("if value ~= -1024 then error('st not defined in Legacy') end");
#else
  for (uint8_t i = 0; i < 4; i ++)
    anaSetFiltered(i, -1024);
  luaExecStr("value = getValue('thr')");
  luaExecStr("if value ~= -1024 then error('thr not defined in Legacy') end");
  luaExecStr("value = getValue('ail')");
  luaExecStr("if value ~= -1024 then error('ail not defined in Legacy') end");
  luaExecStr("value = getValue('rud')");
  luaExecStr("if value ~= -1024 then error('rud not defined in Legacy') end");
  luaExecStr("value = getValue('ele')");
  luaExecStr("if value ~= -1024 then error('ele not defined in Legacy') end");
#endif
}

TEST(Lua, ioSeek)
{
  const char io_seek_tst[] =
      "local file_name = \"seek-test.txt\"\n"
      "local file = io.open(file_name, \"w\")\n"
      "io.write(file, \"abcd\")\n"
      "io.close(file)\n"
      "file = io.open(file_name, \"r\")\n"
      // the file should have 4 characters
      "assert(#io.read(file, 32) == 4)\n"
      // io.seek() should return 0 if it is successful
      "assert(io.seek(file, 2) == 0)\n"
      "local r = io.read(file, 32)\n"
      // if reading from position 2,
      // we should read 2 characters,
      "assert(#r == 2)\n";

  luaExecStr(io_seek_tst);
  std::filesystem::remove(simuFatfsGetRealPath("seek-test.txt"));
}

#if defined(MODULE_BATTERY_SENSOR)
// Fixed names, so scripts work whatever language the source names are in
TEST(Lua, batterySensorFields)
{
  char lua[256];
  for (auto f : {std::make_pair("tx-current", (int)MIXSRC_TX_BAT_CURRENT),
                 std::make_pair("tx-power", (int)MIXSRC_TX_BAT_POWER)}) {
    snprintf(lua, sizeof(lua),
             "local info = getFieldInfo('%s')\n"
             "if info == nil or info.id ~= %d then error('id') end\n"
             "if math.type(getValue('%s')) ~= 'float' then error('float') end",
             f.first, f.second, f.first);
    EXPECT_TRUE(__luaExecStr(lua)) << f.first;
  }
}
#endif

TEST(Lua, setTelemetryValueUnits)
{
  MODEL_RESET();
  allowNewSensors = true;

  luaExecStr("assert(setTelemetryValue(0x5000, 0, 1, 42, UNIT_SECONDS, 0, 'Tim'))");
  EXPECT_EQ(g_model.telemetrySensors[0].unit, UNIT_SECONDS);
  EXPECT_STREQ(STR_VTELEMUNIT[UNIT_SECONDS], "s");
  EXPECT_STREQ(STR_VTELEMUNIT[UNIT_MINUTES], "min");
  EXPECT_STREQ(STR_VTELEMUNIT[UNIT_HOURS], "h");

  // units that cannot be stored in a sensor fall back to raw
  luaExecStr("assert(setTelemetryValue(0x5100, 0, 1, 7, 60, 0, 'Bad'))");
  EXPECT_EQ(g_model.telemetrySensors[1].unit, UNIT_RAW);

  allowNewSensors = false;
}

static std::string luaErrorOf(const char * str)
{
  luaExecStr("return 0");  // makes sure there is a state
  if (luaL_dostring(lsScripts, str) == LUA_OK) return "";
  std::string error = lua_tostring(lsScripts, -1);
  lua_pop(lsScripts, 1);
  return error;
}

TEST(Lua, builtInTablesAreReadOnly)
{
  // fields that exist: these tables are in flash
  for (auto str : {"math.pi = 3", "string.format = nil", "bit32.band = 1",
                   "lcd.clear = print", "io.open = 0",
                   "rawset(math, 'pi', 3)", "local t = math; t.pi = 3"}) {
    EXPECT_NE(luaErrorOf(str).find("readonly"), std::string::npos) << str;
  }
  // and new ones
  EXPECT_NE(luaErrorOf("math.foo = 3").find("eadonly"), std::string::npos);

  luaExecStr("assert(math.pi > 3.14 and math.foo == nil)");
  luaExecStr("assert(string.format('%d', 5) == '5')");

  // a script may still hide a built-in name with a global of its own
  luaExecStr("local p = print; print = 5; assert(print == 5); print = nil; "
             "assert(print == p)");
}

TEST(Lua, globalsWithOtherKeys)
{
  luaExecStr("assert(_ENV[1] == nil and _ENV[2.5] == nil)");
  luaExecStr("assert(_ENV[true] == nil and _ENV[print] == nil)");
  luaExecStr("assert(_ENV[string.rep('x', 100)] == nil)");
}

TEST(Lua, builtInNames)
{
  // more names than the cache of linit.c holds, several times over
  luaExecStr(
      "local names, first = {}, {} "
      "for _, prefix in ipairs{'EVT_ENTER_', 'EVT_EXIT_', 'EVT_MODEL_', "
      "    'EVT_SYS_', 'EVT_TELEM_', 'EVT_PAGEUP_', 'EVT_PAGEDN_'} do "
      "  for _, name in ipairs{'FIRST', 'BREAK', 'LONG', 'REPT'} do "
      "    names[#names + 1] = prefix .. name "
      "  end "
      "end "
      "for i = 1, 70 do names[#names + 1] = 'noSuchName' .. i end "
      "for _, name in ipairs{'SOLID', 'DOTTED', 'SMLSIZE', "
      "    'MIDSIZE', 'DBLSIZE', 'XXLSIZE', 'LEFT', 'RIGHT', 'INVERS', "
      "    'BLINK', 'LCD_W', 'LCD_H', 'PREC1', 'PREC2', 'VALUE', 'SOURCE', "
      "    'getTime', 'getValue', 'getVersion', 'getDateTime', 'playTone', "
      "    'playFile', 'loadScript', 'type', 'pairs', 'ipairs', 'print', "
      "    'tostring', 'tonumber', 'select', 'error', 'assert'} do "
      "  names[#names + 1] = name "
      "  assert(_ENV[name] ~= nil, name) "
      "end "
      "for i, name in ipairs(names) do first[i] = _ENV[name] end "
      "for step = 1, 9 do "
      "  for i = #names, 1, -step do "
      "    assert(_ENV[names[i]] == first[i], names[i]) "
      "  end "
      "end "
      "for i = 1, 70 do assert(_ENV['noSuchName' .. i] == nil) end "
      "assert(SOLID ~= DOTTED and getTime ~= getValue)");
}

TEST(Lua, usedBuiltInNamesStayHidden)
{
  luaExecStr(
      "for i = 1, 3 do "
      "  assert(getTime and SOLID and math.floor(2.5) == 2) "
      "  assert(rawget(_G, 'getTime') == nil and rawget(_G, 'SOLID') == nil) "
      "end "
      // listing the globals while using more names
      "for k in pairs(_G) do "
      "  assert(type(k) == 'string' and DOTTED ~= nil and tostring(k) == k) "
      "  assert(k ~= 'getTime' and k ~= 'type' and k ~= 'DOTTED') "
      "end "
      // a global of the script comes first, also after the name was used
      "local f = getTime; getTime = 7; assert(getTime == 7) "
      "getTime = nil; assert(getTime == f) "
      "collectgarbage() assert(getTime == f and SOLID ~= DOTTED)");
}

TEST(Lua, usedBuiltInNamesAreRemembered)
{
  luaExecStr(
      "local used = getmetatable(_G).__index "
      "local function has(name) return rawget(used, name) ~= nil end "
      // the libraries are there from the start
      "for _, name in ipairs{'math', 'string', 'table', 'bit32', 'io', 'lcd', "
      "    'model', 'Bitmap', 'lvgl'} do "
      "  assert(has(name) and _ENV[name] == rawget(used, name), name) "
      "end "
      "assert(math.floor and string.format and table.concat and bit32.band) "
      "assert(io.open and lcd.clear and model.getInfo and Bitmap.open) "
      "local x = MIDSIZE, playTone; "
      "assert(has('MIDSIZE') and has('playTone')) "
      // names that do not exist are not kept
      "for i = 1, 3 do assert(noSuchName == nil and not has('noSuchName')) end "
      // constants that are strings are the same on each use
      "for i = 1, 3 do assert(type(CHAR_UP) == 'string') end");
}

static int hookCalls;

static int countHookCalls(int mask, int count)
{
  auto hook = lua_gethook(lsScripts);
  auto hookMask = lua_gethookmask(lsScripts);
  auto hookCount = lua_gethookcount(lsScripts);

  hookCalls = 0;
  lua_sethook(lsScripts, [](lua_State *, lua_Debug * ar) {
    if (ar->event == LUA_HOOKCOUNT) hookCalls += 1;
  }, mask, count);
  luaExecStr("local function f(n) return n > 0 and f(n - 1) or 0 end "
             "local t = {} for i = 1, 500 do t[i % 7] = f(i % 5) .. 'x' end");
  lua_sethook(lsScripts, hook, hookMask, hookCount);

  return hookCalls;
}

TEST(Lua, instructionCount)
{
  luaExecStr("return 0");  // makes sure there is a state

  int instructions = countHookCalls(LUA_MASKCOUNT, 1);
  EXPECT_GT(instructions, 10000);
  for (int count : {2, 3, 100, 200, 9999}) {
    EXPECT_EQ(countHookCalls(LUA_MASKCOUNT, count), instructions / count);
    EXPECT_EQ(countHookCalls(LUA_MASKCOUNT | LUA_MASKLINE, count),
              instructions / count);
  }
}

static const char* deepest;

static int markStack(lua_State* L)
{
  auto here = (const char*)__builtin_frame_address(0);
  if (here < deepest) deepest = here;
  return 0;
}

// Runs a script as if only 'size' bytes of stack were left. The script calls
// mark() where it is deep.
static void execOnStack(size_t size, const char* script)
{
  auto top = (const char*)__builtin_frame_address(0);
  deepest = top;
  lua_register(lsScripts, "mark", markStack);
  lua_setcstack(top - size, size / 4);
  luaExecStr(script);
  lua_setcstack(nullptr, 0);
  EXPECT_GT(deepest, top - size) << script;
}

TEST(Lua, nestedCallsStopBeforeStackOverflow)
{
  // each function calls itself through C code, without end
  const char* endless[] = {
      "function f() mark() local ok, e = pcall(f) error(e, 0) end",
      "function f() mark() return (string.gsub('a', 'a', f)) end",
      "function f() mark() table.sort({1, 2}, f) end",
      "function f() mark() return setmetatable({}, {__index = f}).x end",
      "function f() mark() return tostring(setmetatable({}, {__tostring = f})) end",
  };

  for (auto define : endless) {
    luaExecStr(define);
    // the same few times: nothing may be left of the previous error
    execOnStack(64 * 1024,
        "for i = 1, 3 do "
        "  local ok, message = pcall(f) "
        "  assert(not ok and string.find(message, 'C stack overflow'), message) "
        "end");
    luaExecStr("assert(pcall(string.rep, 'x', 3))");
  }
  luaExecStr("f = nil");
}

TEST(Lua, nestedCallsErrorHandler)
{
  luaExecStr("function f() mark() local ok, e = pcall(f) error(e, 0) end");
  execOnStack(64 * 1024,
      "local ok, message = xpcall(f, function(m) return 'handled ' .. m end) "
      "assert(not ok and string.find(message, 'C stack overflow'), message)");
  // the handler overflows too
  execOnStack(64 * 1024,
      "local function g() mark() string.gsub('a', 'a', g) end "
      "assert(not xpcall(g, g))");
  luaExecStr("f = nil");
}

TEST(Lua, nestedSyntaxStopsBeforeStackOverflow)
{
  const char* script =
      "local code = 'return ' .. string.rep('{', 150) .. string.rep('}', 150) "
      "local f, message = load(code) "
      "assert((f ~= nil) == enough, message) "
      "assert(enough or string.find(message, 'C stack overflow'), message) "
      "local text = string.rep('a', 300) "
      "local ok, message = pcall(string.find, text, string.rep('a?', 190)) "
      "assert(ok == enough, message) "
      "assert(enough or string.find(message, 'C stack overflow'), message)";

  luaExecStr("enough = true");
  luaExecStr(script);
  luaExecStr("enough = false");
  execOnStack(12 * 1024, script);
  luaExecStr("enough = nil");
}

#if defined(COLORLCD)
#include "lua/widgets_allocator.h"

static void useWidgetsState(lua_State* L)
{
  ASSERT_NE(L, nullptr);
  luaL_openlibs(L);
  // The value stack and the call records outgrow the fast memory, then shrink
  int result = luaL_dostring(L,
      "local function depth(n) if n == 0 then return 0 end "
      "  local a, b, c = n, n + 1, n + 2 "
      "  return 1 + depth(n - 1) + (a + b + c) * 0 end "
      "for _, n in ipairs({5, 30, 31, 32, 33, 60, 120, 700, 3, 90, 2, 1500}) do "
      "  assert(depth(n) == n) "
      "  collectgarbage() "
      "  assert(depth(n) == n) "
      "end "
      "assert(not pcall(function() "
      "  local function f() return 1 + f() end f() end)) "
      "collectgarbage() "
      "f = depth "
      // each state remembers the built-in names on its own
      "assert(SOLID ~= DOTTED and type(getTime) == 'function') "
      "return depth(200)");
  EXPECT_EQ(result, LUA_OK) << lua_tostring(L, -1);
  EXPECT_EQ(lua_tointeger(L, -1), 200);
  lua_settop(L, 0);

  // Coroutines have their own stack and call records
  lua_State* threads[40];
  ASSERT_TRUE(lua_checkstack(L, 40));
  for (auto& thread : threads) thread = lua_newthread(L);
  for (int n = 1; n < 60; n += 7) {
    for (auto thread : threads) {
      lua_getglobal(thread, "f");
      lua_pushinteger(thread, n);
      ASSERT_EQ(lua_pcall(thread, 1, 1, 0), LUA_OK);
      EXPECT_EQ(lua_tointeger(thread, -1), n);
      lua_settop(thread, 0);
    }
    lua_gc(L, LUA_GCCOLLECT, 0);
  }
  lua_settop(L, 0);
  lua_gc(L, LUA_GCCOLLECT, 0);
}

TEST(Lua, widgetsAllocator)
{
  void* firstRecord = luaWidgetsAlloc(nullptr, nullptr, LUA_BLOCKCALLINFO,
                                      sizeof(CallInfo));
  luaWidgetsAlloc(nullptr, firstRecord, sizeof(CallInfo), 0);

  lua_State* first = lua_newstate(luaWidgetsAlloc, nullptr);
  useWidgetsState(first);

  // while the fast memory is taken, another state runs from the heap
  lua_State* second = lua_newstate(luaWidgetsAlloc, nullptr);
  EXPECT_NE(first, second);
  useWidgetsState(second);
  useWidgetsState(first);
  lua_close(second);
  useWidgetsState(first);
  lua_close(first);

  // all of it is free again
  void* record = luaWidgetsAlloc(nullptr, nullptr, LUA_BLOCKCALLINFO,
                                 sizeof(CallInfo));
  EXPECT_EQ(record, firstRecord);
  luaWidgetsAlloc(nullptr, record, sizeof(CallInfo), 0);
  for (int i = 0; i < 3; i += 1) {
    lua_State* next = lua_newstate(luaWidgetsAlloc, nullptr);
    EXPECT_EQ(first, next);
    useWidgetsState(next);
    lua_close(next);
  }
}
#endif

#endif   // #if defined(LUA)
