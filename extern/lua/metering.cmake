# luaembed_meter_libraries(SRC_DIR OUT_DIR): writes copies of lstrlib.c and
# ltablib.c that count their loop steps (fastpath/luaembed_meter.h), so that
# an instruction budget and interrupt() reach them. Only counting is added:
# results, errors and metamethods stay those of Lua. Works for all supported
# Lua versions; an edit that does not fit a new Lua release stops the
# configuration here instead of leaving a loop uncounted.

# Replaces OLD, which must occur exactly COUNT times, in the variable
# METERED_TEXT of the caller.
function(luaembed_meter_edit COUNT OLD NEW)
	string(REPLACE "${OLD}" "" without "${METERED_TEXT}")
	string(LENGTH "${METERED_TEXT}" length)
	string(LENGTH "${without}" length_without)
	string(LENGTH "${OLD}" length_old)
	math(EXPR expected "${length} - ${COUNT} * ${length_old}")
	if(NOT length_without EQUAL expected)
		message(FATAL_ERROR "extern/lua/metering.cmake does not fit this Lua version: expected ${COUNT} x in ${METERED_FILE}:\n${OLD}")
	endif()
	string(REPLACE "${OLD}" "${NEW}" result "${METERED_TEXT}")
	set(METERED_TEXT "${result}" PARENT_SCOPE)
endfunction()

function(luaembed_meter_write PATH)
	set(text "/* Modified by luaembed (extern/lua/metering.cmake): counts loop steps. */\n${METERED_TEXT}")
	set(old "")
	if(EXISTS "${PATH}")
		file(READ "${PATH}" old)
	endif()
	if(NOT old STREQUAL text) # unchanged: no rebuild
		file(WRITE "${PATH}" "${text}")
	endif()
endfunction()

function(luaembed_meter_libraries SRC_DIR OUT_DIR)
	# ---- lstrlib.c: pattern matching and plain search ----
	set(METERED_FILE lstrlib.c)
	file(READ "${SRC_DIR}/lstrlib.c" METERED_TEXT)
	luaembed_meter_edit(1 [==[#include "lualib.h"
]==] [==[#include "lualib.h"
#include "luaembed_meter.h"
]==])
	luaembed_meter_edit(1 [==[  lua_State *L;
  int matchdepth;]==] [==[  lua_State *L;
  size_t steps;  /* counted, not reported yet */
  int matchdepth;]==])
	luaembed_meter_edit(1 [==[  ms->src_init = s;
]==] [==[  ms->src_init = s;
  ms->steps = 0;
]==])
	# Every pattern item tried.
	luaembed_meter_edit(1 [==[  init: /* using goto to optimize tail recursion */
]==] [==[  init: /* using goto to optimize tail recursion */
  luaembed_step(ms->L, &ms->steps, 1);
]==])
	# A long [set] is read once per character.
	luaembed_meter_edit(1 [==[static const char *classend (MatchState *ms, const char *p) {
]==] [==[static const char *classend (MatchState *ms, const char *p) {
  const char *start = p;
]==])
	luaembed_meter_edit(1 [==[      } while (*p != ']');
]==] [==[      } while (*p != ']');
      luaembed_step(ms->L, &ms->steps, (size_t)(p - start) / 16);
]==])
	luaembed_meter_edit(1 [==[      case '[': return matchbracketclass(c, p, ep-1);]==]
[==[      case '[':
        luaembed_step(ms->L, &ms->steps, (size_t)(ep - p) / 16);
        return matchbracketclass(c, p, ep-1);]==])
	luaembed_meter_edit(1 [==[    while (++s < ms->src_end) {
]==] [==[    while (++s < ms->src_end) {
      luaembed_step(ms->L, &ms->steps, 1);
]==])
	# max_expand: after the loop, which one pass over the subject bounds.
	luaembed_meter_edit(1 [==[  while (singlematch(ms, s + i, p, ep))
    i++;
]==] [==[  while (singlematch(ms, s + i, p, ep))
    i++;
  luaembed_step(ms->L, &ms->steps, (size_t)i);
]==])
	luaembed_meter_edit(1 [==[      memcmp(ms->capture[l].init, s, len) == 0)]==]
[==[      !luaembed_differs(ms->L, &ms->steps, ms->capture[l].init, s, len))]==])
	# gsub: a replacement of many empty captures.
	luaembed_meter_edit(1 [==[    p++;  /* skip ESC */
]==] [==[    p++;  /* skip ESC */
    luaembed_step(L, &ms->steps, 1);
]==])
	luaembed_meter_edit(1 [==[static const char *lmemfind (const char *s1,]==]
[==[static const char *lmemfind (lua_State *L, const char *s1,]==])
	luaembed_meter_edit(1 [==[lmemfind(s + init,]==] [==[lmemfind(L, s + init,]==])
	luaembed_meter_edit(1 [==[    const char *init;  /* to search for a '*s2' inside 's1' */
]==] [==[    const char *init;  /* to search for a '*s2' inside 's1' */
    size_t steps = 0;
]==])
	luaembed_meter_edit(1 [==[      init++;   /* 1st char is already checked */
      if (memcmp(init, s2+1, l2) == 0)]==] [==[      init++;   /* 1st char is already checked */
      luaembed_step(L, &steps, 1);
      if (!luaembed_differs(L, &steps, init, s2+1, l2))]==])
	# string.rep("", n) looped n times before Lua 5.5.
	if(METERED_TEXT MATCHES "size_t l, lsep;")
		luaembed_meter_edit(1 [==[  if (n <= 0)
    lua_pushliteral(L, "");]==] [==[  if (n <= 0 || (l | lsep) == 0)
    lua_pushliteral(L, "");]==])
	endif()
	luaembed_meter_write("${OUT_DIR}/lstrlib.c")

	# ---- ltablib.c: element loops and sort comparisons ----
	set(METERED_FILE ltablib.c)
	file(READ "${SRC_DIR}/ltablib.c" METERED_TEXT)
	luaembed_meter_edit(1 [==[#include "lualib.h"
]==] [==[#include "lualib.h"
#include "luaembed_meter.h"
]==])
	luaembed_meter_edit(1 [==[      for (i = e; i > pos; i--) {  /* move up elements */
]==] [==[      size_t steps = 0;
      for (i = e; i > pos; i--) {  /* move up elements */
        luaembed_step(L, &steps, 1);
]==])
	luaembed_meter_edit(1 [==[  for ( ; pos < size; pos++) {
]==] [==[  size_t steps = 0;
  for ( ; pos < size; pos++) {
    luaembed_step(L, &steps, 1);
]==])
	luaembed_meter_edit(1 [==[    lua_Integer n, i;
]==] [==[    lua_Integer n, i;
    size_t steps = 0;
]==])
	luaembed_meter_edit(2 [==[        lua_geti(L, 1, f + i);
]==] [==[        luaembed_step(L, &steps, 1);
        lua_geti(L, 1, f + i);
]==])
	luaembed_meter_edit(1 [==[  for (; i < last; i++) {
]==] [==[  size_t steps = 0;
  for (; i < last; i++) {
    luaembed_step(L, &steps, 1);
]==])
	luaembed_meter_edit(1 [==[static int sort_comp (lua_State *L, int a, int b) {
]==] [==[static int sort_comp (lua_State *L, size_t *steps, int a, int b) {
  luaembed_step(L, steps, 1);
]==])
	luaembed_meter_edit(5 "sort_comp(L, " "sort_comp(L, steps, ")
	luaembed_meter_edit(1 "static IdxT partition (lua_State *L, " "static IdxT partition (lua_State *L, size_t *steps, ")
	luaembed_meter_edit(1 "partition(L, " "partition(L, steps, ")
	luaembed_meter_edit(1 "static void auxsort (lua_State *L, " "static void auxsort (lua_State *L, size_t *steps, ")
	luaembed_meter_edit(2 "      auxsort(L, " "      auxsort(L, steps, ")
	luaembed_meter_edit(1 "    auxsort(L, 1, (IdxT)n, 0);" "    size_t steps = 0;\n    auxsort(L, &steps, 1, (IdxT)n, 0);")
	luaembed_meter_write("${OUT_DIR}/ltablib.c")
endfunction()
