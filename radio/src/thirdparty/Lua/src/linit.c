/*
** $Id: linit.c,v 1.39.1.1 2017/04/19 17:20:42 roberto Exp $
** Initialization of libraries for lua.c and other clients
** See Copyright Notice in lua.h
*/


#define linit_c
#define LUA_LIB
#define LUA_CORE

#include "lprefix.h"
#include <stddef.h>
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include <stddef.h>
#include <string.h>

#include "lstring.h"
#include "ltable.h"
#include "lstate.h"
#include "lgc.h"
#include "lapi.h"

#include "lua/api_filesystem.h"
#include "lua/api_colorlcd.h"

extern LROT_TABLE(iolib);
extern LROT_TABLE(strlib);
extern LROT_TABLE(mathlib);
extern LROT_TABLE(bitlib);

extern LROT_TABLE(etxlib);
extern LROT_TABLE(etxcst);
extern LROT_TABLE(etxstr);
extern LROT_TABLE(etxdir);

extern LROT_TABLE(lcdlib);
extern LROT_TABLE(modellib);
extern LROT_TABLE(bitmaplib);

#if defined(COLORLCD)
extern LROT_TABLE(lvgllib);
extern LROT_TABLE(tablib);
extern LROT_TABLE(colorlib);
#endif

/* _G __index -> (used symbols __index ->) rotables __index -> _index_hook_fct */
extern LROT_TABLE(rotables_meta);
extern LROT_TABLE(base_func);

static const ROTable* const _global_symbols[] = {
  LROT_TABLEREF(base_func),
  LROT_TABLEREF(etxlib),
  LROT_TABLEREF(etxdir),
  LROT_TABLEREF(etxcst),
  LROT_TABLEREF(etxstr),
#if defined(COLORLCD)
  LROT_TABLEREF(colorlib),
#endif
  NULL,
};

/*
** Scripts ask for the same few symbols again and again: remember the entries
** found last, by hash of the key. The tables are constant, so the entries stay
** valid.
*/
#define SYMBOL_CACHE_SIZE 64  /* must be a power of 2 */

static const TValue* find_symbol(TString* key)
{
  static const ROTable_entry* cache[SYMBOL_CACHE_SIZE];
  const ROTable_entry** cached = &cache[lmod(key->hash, SYMBOL_CACHE_SIZE)];
  const ROTable* const* t;

  if (*cached && strcmp((*cached)->key, getstr(key)) == 0)
    return &(*cached)->value;

  for (t = _global_symbols; *t; t++) {
    const TValue* res = luaH_getshortstr((Table*)*t, key);
    if (!ttisnil(res)) {
      *cached = cast(const ROTable_entry*,
                     cast(const char*, res) - offsetof(ROTable_entry, value));
      return res;
    }
  }

  return luaO_nilobject;
}

#if defined(COLORLCD)
/*
** The symbols a state has used are kept in a table between _G and rotables, so
** that the next use does not call _index_hook_fct. They are not stored in _G,
** where scripts would see them with pairs() or rawget().
*/
static const char used_symbols_key = 0;

extern LROT_TABLE(rotables);

void luaL_pushusedsymbols(lua_State * L)
{
  const ROTable_entry* e;

  lua_newtable(L);
  /* the libraries first: finding them must not get slower */
  for (e = LROT_TABLEREF(rotables)->entry; e->key; e++) {
    lua_pushstring(L, e->key);
    setobj2s(L, L->top, &e->value);
    api_incr_top(L);
    lua_rawset(L, -3);
  }
  lua_pushvalue(L, -1);
  lua_rawsetp(L, LUA_REGISTRYINDEX, &used_symbols_key);
}

/* key on top of the stack */
static void keep_symbol(lua_State * L, const TValue* res)
{
  lua_rawgetp(L, LUA_REGISTRYINDEX, &used_symbols_key);
  if (lua_istable(L, -1)) {
    lua_pushvalue(L, -2);
    setobj2s(L, L->top, res);
    api_incr_top(L);
    lua_rawset(L, -3);
  }
  lua_pop(L, 1);
}
#endif

static int _index_hook_fct(lua_State * L)
{
  const TValue* res;

  lua_lock(L);
  if (!ttisshrstring(L->top - 1)) {  /* no symbol has such a key */
    setnilvalue(L->top - 1);
    lua_unlock(L);
    return 1;
  }
  res = find_symbol(tsvalue(L->top - 1));

  if (ttislightuserdata(res)) {
    /* strings are encoded as light user data */
    setsvalue2s(L, L->top - 1, luaS_new(L, pvalue(res)));
  } else {
#if defined(COLORLCD)
    if (!ttisnil(res)) keep_symbol(L, res);
#endif
    setobj2s(L, L->top - 1, res);
  }
  lua_unlock(L);

  return 1;
}

/* rotables is inserted in luaopen_base */
LROT_BEGIN(rotables_meta, NULL, LROT_MASK_INDEX)
  LROT_FUNCENTRY( __index, _index_hook_fct )
LROT_END(rotables_meta, NULL, LROT_MASK_INDEX)

LROT_BEGIN(rotables, LROT_TABLEREF(rotables_meta), 0)
  LROT_TABENTRY( _G, base_func)
  LROT_TABENTRY( io, iolib )
  LROT_TABENTRY( string, strlib )
  LROT_TABENTRY( math, mathlib )
  LROT_TABENTRY( bit32, bitlib )
  LROT_TABENTRY( lcd, lcdlib )
  LROT_TABENTRY( model, modellib )
  LROT_TABENTRY( bitmap, bitmaplib )
  LROT_TABENTRY( Bitmap, bitmaplib ) /* TODO: obsolete after 2.11 */
#if defined(COLORLCD)
  LROT_TABENTRY( lvgl, lvgllib )
  LROT_TABENTRY( table, tablib )
#endif
  LROT_TABENTRY( ROM, rotables )
LROT_END(rotables, LROT_TABLEREF(rotables_meta), 0)

LROT_BEGIN(lua_libs, NULL, 0)
  LROT_FUNCENTRY( _G,        luaopen_base )
  LROT_FUNCENTRY( io,        luaopen_io )
  LROT_FUNCENTRY( dir,       luaopen_etxdir )
  LROT_FUNCENTRY( bitmap_mt, luaopen_bitmap )
#if defined(COLORLCD)
  LROT_FUNCENTRY( lvgl_mt,   luaopen_lvgl )
  LROT_FUNCENTRY( package,   luaopen_package )
#endif
#if defined(LUA_ENABLE_STRLIB_MT)
  LROT_FUNCENTRY( string,    luaopen_string )
#endif
LROT_END(lua_libs, NULL, 0)


LUALIB_API void luaL_openlibs (lua_State *L) {
  const ROTable_entry *p = LROT_TABLEREF(lua_libs)->entry;
  /* Now do lua opens */
  for ( ; p->key; p++) {
    if (ttislcf(&p->value) && fvalue(&p->value))
      luaL_requiref(L, p->key, fvalue(&p->value), 1);
  }
}
