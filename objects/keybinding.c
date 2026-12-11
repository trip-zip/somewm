#include "keybinding.h"
#include "key.h"
#include "screen.h"
#include "luaa.h"
#include "client.h"
#include "common/luaobject.h"
#include "signal.h"
#include "../somewm_api.h"
#include "../globalconf.h"
#include <xkbcommon/xkbcommon.h>

/* Lua state - stored globally for keypress callback */
static lua_State *global_L = NULL;

/* Emits on every matching key, the last match in the array first. A
 * client's keys get the client as their one argument. A handler may remove
 * keys or replace the array, so every match is on the stack, and kept alive
 * there, before the first emit. */
static int
key_array_emit(key_array_t *keys, client_t *c, uint32_t mods, uint32_t keycode,
		xkb_keysym_t base_sym, bool is_keypress)
{
	lua_State *L = global_L;
	xkb_keysym_t lower_base = xkb_keysym_to_lower(base_sym);
	int nargs = c ? 1 : 0;
	int matched = 0;
	int owner;

	/* Three slots cover one push plus its temporaries. No protected call
	 * surrounds this code, so luaL_checkstack would not be caught. */
	if (!L || !lua_checkstack(L, 3))
		return 0;
	if (c)
		luaA_object_push(L, c);
	owner = lua_gettop(L);

	foreach(item, *keys) {
		keyb_t *key = *item;
		if (!key || key->modifiers != mods
				|| !((key->keycode && key->keycode == keycode)
					|| (key->keysym && key->keysym == lower_base)))
			continue;
		/* Out of stack: emit what was collected. */
		if (!lua_checkstack(L, 3))
			break;
		if (c)
			luaA_object_push_item(L, owner, key);
		else
			luaA_object_push(L, key);
		matched++;
	}

	for (int i = 0; i < matched; i++) {
		if (c)
			lua_pushvalue(L, owner);
		luaA_awm_object_emit_signal(L, -nargs - 1,
				is_keypress ? "press" : "release", nargs);
		lua_pop(L, 1);
	}
	lua_pop(L, nargs);
	return matched > 0;
}

int
luaA_key_check_and_emit(uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress)
{
	return key_array_emit(&globalconf.keys, NULL, mods, keycode, base_sym, is_keypress);
}

int
luaA_client_key_check_and_emit(client_t *c, uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress)
{
	if (!c)
		return 0;
	return key_array_emit(&c->keys, c, mods, keycode, base_sym, is_keypress);
}

/** Setup the keybinding module
 */
void
luaA_keybinding_setup(lua_State *L)
{
	global_L = L;
}
