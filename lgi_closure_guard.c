/* lgi_closure_guard.c — LD_PRELOAD interposition for Lgi FFI closures.
 *
 * Wraps ffi_prep_closure_loc() to tag each Lgi-originated closure with
 * a generation number. On hot-reload, somewm bumps the generation via
 * lgi_guard_bump_generation() (resolved through dlsym). Stale closures
 * from previous Lua states become no-ops instead of SEGVing, and each
 * generation says so once.
 *
 * Libffi marshals the call before entering the wrapper, so the closure
 * keeps its own copy of the call interface and its types. Modules still
 * need to release their registrations on "exit".
 *
 * Build: shared_library in meson.build
 * Usage: LD_PRELOAD=/usr/local/lib/liblgi_closure_guard.so somewm
 */

#define _GNU_SOURCE
#include <ffi.h>
#include <glib.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <lua.h>
#include <lauxlib.h>

/* Exported on purpose. somewm resolves the lgi_guard_* functions with
 * dlsym(), and the *_impl functions are the versioned libffi symbols. */
int lgi_guard_live_count(int generation);
void lgi_guard_bump_generation(void);
void lgi_guard_mark_ready(void);
ffi_status ffi_prep_closure_loc_impl(ffi_closure *closure, ffi_cif *cif,
	void (*fun)(ffi_cif *, void *, void **, void *),
	void *user_data, void *codeloc);
void ffi_closure_free_impl(void *closure);

/* ================================================================
 * Lgi internal structures (from lgi/callable.c, version 0.9.2)
 * Replicated here to validate closure state before dispatch.
 *
 * Layout (confirmed from lgi source):
 *   FfiClosure = { ffi_closure, *block, union{callable_ref+target_ref | call_addr}, bits }
 *   FfiClosureBlock = { FfiClosure (first closure inline), Callback, count, FfiClosure*[] }
 *   Callback = { lua_State *L, int thread_ref, gpointer state_lock }
 * ================================================================ */

typedef struct _LgiCallback {
	lua_State *L;
	int thread_ref;
	gpointer state_lock;
} LgiCallback;

typedef struct _LgiFfiClosureBlock LgiFfiClosureBlock;

typedef struct _LgiFfiClosure {
	ffi_closure ffi_closure_inner;
	LgiFfiClosureBlock *block;
	union {
		struct {
			int callable_ref;
			int target_ref;
		};
		gpointer call_addr;
	};
	guint autodestroy : 1;
	guint created : 1;
} LgiFfiClosure;

struct _LgiFfiClosureBlock {
	LgiFfiClosure ffi_closure;  /* first closure inline */
	LgiCallback callback;
	int closures_count;
	LgiFfiClosure *ffi_closures[1];
};

/* ================================================================
 * Guard state
 * ================================================================ */

static volatile gint lgi_guard_generation = 0;
static volatile gint lgi_guard_ready_gen = 0;
static volatile gint lgi_guard_wrapped = 0;
static volatile gint lgi_guard_total = 0;
static volatile gint lgi_guard_blocked = 0;

/* Whether this generation has already reported a block, so a stale 100ms timer
 * names itself once instead of every tick. */
static volatile gint lgi_guard_reported = 0;

typedef struct {
	void (*real_fn)(ffi_cif *, void *, void **, void *);
	void *real_user_data;
	gint generation;
	ffi_cif cif;
	ffi_cif *original_cif;
	GPtrArray *type_storage;
} LgiGuardWrapper;

/* Both the argument array and nested type descriptions can belong to Lua. */
static ffi_type *
guard_copy_type(LgiGuardWrapper *w, const ffi_type *type)
{
	ffi_type *copy = g_new(ffi_type, 1);
	*copy = *type;
	g_ptr_array_add(w->type_storage, copy);

	if (type->elements) {
		size_t count = 0;
		while (type->elements[count])
			count++;
		copy->elements = g_new0(ffi_type *, count + 1);
		g_ptr_array_add(w->type_storage, copy->elements);
		for (size_t i = 0; i < count; i++)
			copy->elements[i] = guard_copy_type(w, type->elements[i]);
	}
	return copy;
}

static void
guard_wrapper_free(gpointer data)
{
	LgiGuardWrapper *w = data;
	g_ptr_array_unref(w->type_storage);
	g_free(w);
}

/* Closures wrapped and not yet freed, keyed by the address libffi was given.
 * The counters above only ever grow, so they cannot answer the question a
 * hot-reload needs answered: is anything from the state being torn down still
 * registered with GLib? An lgi closure only outlives its call when something
 * external holds it, so a live one after teardown means a module did not
 * release what it registered. */
static GHashTable *live_closures = NULL;
static GMutex live_lock;

/** How many wrapped closures are still alive.
 * \param generation Count only this generation, or -1 for all of them.
 */
int lgi_guard_live_count(int generation)
{
	GHashTableIter iter;
	gpointer value;
	int count = 0;

	g_mutex_lock(&live_lock);
	if (live_closures) {
		g_hash_table_iter_init(&iter, live_closures);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			LgiGuardWrapper *w = value;
			if (generation < 0 || w->generation == generation)
				count++;
		}
	}
	g_mutex_unlock(&live_lock);
	return count;
}


void lgi_guard_bump_generation(void)
{
	gint old_gen = g_atomic_int_get(&lgi_guard_generation);
	gint new_gen = g_atomic_int_add(&lgi_guard_generation, 1) + 1;

	/* No generation is ready until mark_ready names one. Leaving the old
	 * generation ready here would let the closures of the state being torn
	 * down dispatch for the whole rebuild, which spans the lua_close() that
	 * frees what they point at. */
	g_atomic_int_set(&lgi_guard_ready_gen, -1);
	g_atomic_int_set(&lgi_guard_reported, 0);

	fprintf(stderr, "somewm: lgi_guard: bumped to generation %d "
		"(wrapped %d/%d, blocked %d, live %d, live in generation %d: %d)\n",
		new_gen,
		g_atomic_int_get(&lgi_guard_wrapped),
		g_atomic_int_get(&lgi_guard_total),
		g_atomic_int_get(&lgi_guard_blocked),
		lgi_guard_live_count(-1),
		old_gen, lgi_guard_live_count(old_gen));
}

void lgi_guard_mark_ready(void)
{
	gint gen = g_atomic_int_get(&lgi_guard_generation);
	g_atomic_int_set(&lgi_guard_ready_gen, gen);
	fprintf(stderr, "somewm: lgi_guard: generation %d marked ready\n", gen);
}

/* ================================================================
 * Closure wrapper
 * ================================================================ */

/* Validate that the Lgi closure's internal state is usable.
 * Returns TRUE if the closure can safely be dispatched. */
/* Validate that the Lgi closure's internal state is usable.
 * Returns TRUE if the closure can safely be dispatched.
 * Mirrors the checks closure_callback does before calling into Lua. */
static gboolean
lgi_closure_is_valid(void *closure_arg)
{
	LgiFfiClosure *closure = closure_arg;
	if (!closure || !closure->block)
		return FALSE;

	LgiFfiClosureBlock *block = closure->block;
	lua_State *L = block->callback.L;
	if (!L)
		return FALSE;

	int top = lua_gettop(L);

	/* Check thread_ref — closure_callback does this first */
	lua_rawgeti(L, LUA_REGISTRYINDEX, block->callback.thread_ref);
	if (lua_type(L, -1) != LUA_TTHREAD) {
		lua_settop(L, top);
		return FALSE;
	}
	lua_State *thread_L = lua_tothread(L, -1);
	lua_settop(L, top);
	if (!thread_L)
		return FALSE;

	/* Check callable_ref — this is what crashes as NULL */
	int thread_top = lua_gettop(thread_L);
	lua_rawgeti(thread_L, LUA_REGISTRYINDEX, closure->callable_ref);
	gboolean valid = (lua_touserdata(thread_L, -1) != NULL);
	lua_settop(thread_L, thread_top);

	return valid;
}

static int
lgi_guard_resume_trampoline(lua_State *L)
{
	lua_State *coro = lua_tothread(L, lua_upvalueindex(1));
	if (!coro)
		return luaL_error(L, "invalid coroutine target");

	int nargs = lua_gettop(L);
	if (nargs > 0) {
		if (!lua_checkstack(coro, nargs))
			return luaL_error(L, "too many arguments to resume coroutine");
		lua_xmove(L, coro, nargs);
	}

#if LUA_VERSION_NUM >= 504
	int nres = 0;
	int res = lua_resume(coro, L, nargs, &nres);
#elif LUA_VERSION_NUM >= 502
	int res = lua_resume(coro, L, nargs);
	int nres = lua_gettop(coro);
#else
	int res = lua_resume(coro, nargs);
	int nres = lua_gettop(coro);
#endif

	if (res != 0 && res != LUA_YIELD) {
		lua_xmove(coro, L, 1);
		return lua_error(L);
	}

	if (nres > 0) {
		if (!lua_checkstack(L, nres))
			return luaL_error(L, "too many results from coroutine");
		lua_xmove(coro, L, nres);
	}
	return nres;
}

/* Redirect a yielded coroutine closure through a C trampoline so lgi marshals
 * C arguments onto a fresh non-yielded thread instead of the suspended one.
 *
 * When closure->target_ref == LUA_NOREF, lgi's closure_callback marshals
 * arguments onto the yielded coroutine before calling lua_resume(). Under
 * LuaJIT, any lj_err_throw() during marshaling (a JIT trace abort or a caught
 * pcall error inside lgi's lazy class loader) resets thread_L->status to 0,
 * causing lua_resume() to treat the yielded coroutine as unstarted and try to
 * call the saved bytecode PC on the stack as a number.
 *
 * Replacing target_ref with a C closure holding thread_L makes lgi take its
 * callable path: seeing lua_status(thread_L) != 0, lgi allocates a fresh
 * thread (status 0), marshals arguments there, and calls the trampoline via
 * lua_pcall(), which moves the arguments onto thread_L and calls lua_resume().
 * lgi_closure_destroy() unrefs target_ref when the block is freed.
 *
 * lgi commit 44db274a8 (2017-11-19) marshals on a separate thread and fixes
 * this in lgi. No lgi release contains it, 0.9.2 is the latest. Delete this
 * function and the trampoline once every lgi somewm runs with has it. */
static void
lgi_guard_wrap_yielded_coroutine(void *closure_arg)
{
	LgiFfiClosure *closure = closure_arg;
	if (!closure || !closure->block || !closure->created ||
	    closure->target_ref != LUA_NOREF)
		return;

	LgiFfiClosureBlock *block = closure->block;
	lua_State *L = block->callback.L;
	if (!L)
		return;

	int top = lua_gettop(L);
	if (!lua_checkstack(L, 2))
		return;

	lua_rawgeti(L, LUA_REGISTRYINDEX, block->callback.thread_ref);
	if (lua_type(L, -1) != LUA_TTHREAD) {
		lua_settop(L, top);
		return;
	}
	lua_State *thread_L = lua_tothread(L, -1);
	if (!thread_L || lua_status(thread_L) != LUA_YIELD) {
		lua_settop(L, top);
		return;
	}
	if (thread_L != L && !lua_checkstack(thread_L, 2)) {
		lua_settop(L, top);
		return;
	}

	/* Convert every created coroutine closure in this block before lgi
	 * overwrites block->callback.thread_ref with its fresh thread. */
	lua_pushvalue(L, -1);
	lua_pushcclosure(L, lgi_guard_resume_trampoline, 1);
	closure->target_ref = luaL_ref(L, LUA_REGISTRYINDEX);

	if (block->ffi_closure.created &&
	    &block->ffi_closure != closure &&
	    block->ffi_closure.target_ref == LUA_NOREF) {
		lua_pushvalue(L, -1);
		lua_pushcclosure(L, lgi_guard_resume_trampoline, 1);
		block->ffi_closure.target_ref = luaL_ref(L, LUA_REGISTRYINDEX);
	}
	for (int i = 0; i < block->closures_count; i++) {
		LgiFfiClosure *sib = block->ffi_closures[i];
		if (sib && sib != closure && sib->created &&
		    sib->target_ref == LUA_NOREF) {
			lua_pushvalue(L, -1);
			lua_pushcclosure(L, lgi_guard_resume_trampoline, 1);
			sib->target_ref = luaL_ref(L, LUA_REGISTRYINDEX);
		}
	}

	lua_settop(L, top);
}

static void
lgi_guard_callback(ffi_cif *cif, void *ret, void **args, void *user_data)
{
	LgiGuardWrapper *w = user_data;
	gint ready = g_atomic_int_get(&lgi_guard_ready_gen);

	/* The generation check must stay first. lgi_closure_is_valid() reads
	 * the Lua state the closure was created in, which for any closure that
	 * outlived its state is freed memory. */
	if (w->generation != ready) {
		g_atomic_int_add(&lgi_guard_blocked, 1);
		if (g_atomic_int_compare_and_exchange(&lgi_guard_reported, 0, 1))
			fprintf(stderr, "somewm: lgi_guard: WARNING: blocked a "
				"callback from generation %d (ready %d); a "
				"module did not release what it registered "
				"on \"exit\"\n", w->generation, ready);
		if (ret && cif->rtype->type != FFI_TYPE_VOID)
			memset(ret, 0, cif->rtype->size);
		return;
	}

	/* Validate Lgi internal state before dispatch */
	if (!lgi_closure_is_valid(w->real_user_data)) {
		g_atomic_int_add(&lgi_guard_blocked, 1);
		if (ret && cif->rtype->type != FFI_TYPE_VOID)
			memset(ret, 0, cif->rtype->size);
		return;
	}

	lgi_guard_wrap_yielded_coroutine(w->real_user_data);

	w->real_fn(w->original_cif, ret, args, w->real_user_data);
}

/* ================================================================
 * Lgi detection + interposition
 * ================================================================ */

static gboolean
is_lgi_function(void (*fun)(ffi_cif *, void *, void **, void *))
{
	Dl_info info;
	if (!dladdr((void *)(fun), &info))
		return FALSE;
	if (!info.dli_fname)
		return FALSE;
	return strstr(info.dli_fname, "corelgi") != NULL;
}

/* Interposing means every caller reaches libffi through here, so a symbol this
 * cannot resolve is not a degraded guard, it is a call through NULL on the next
 * closure. Say which symbol and stop. */
static void *
guard_resolve(const char *sym)
{
	void *fn = NULL;

#ifdef __GLIBC__
	fn = dlvsym(RTLD_NEXT, sym, "LIBFFI_CLOSURE_8.0");
#endif
	if (!fn)
		fn = dlsym(RTLD_NEXT, sym);
	if (!fn) {
		const char *err = dlerror();

		fprintf(stderr, "somewm: lgi_guard: FATAL: cannot resolve %s in "
			"libffi (%s)\n", sym, err ? err : "no error reported");
		abort();
	}
	return fn;
}

static ffi_status (*real_ffi_prep)(
	ffi_closure *, ffi_cif *,
	void (*)(ffi_cif *, void *, void **, void *), void *, void *) = NULL;

__asm__(".symver ffi_prep_closure_loc_impl,ffi_prep_closure_loc@@LIBFFI_CLOSURE_8.0");

ffi_status
ffi_prep_closure_loc_impl(ffi_closure *closure, ffi_cif *cif,
	void (*fun)(ffi_cif *, void *, void **, void *),
	void *user_data, void *codeloc)
{
	if (!real_ffi_prep)
		*(void **)&real_ffi_prep = guard_resolve("ffi_prep_closure_loc");

	g_atomic_int_add(&lgi_guard_total, 1);

	if (!is_lgi_function(fun))
		return real_ffi_prep(closure, cif, fun, user_data, codeloc);

	LgiGuardWrapper *w = g_new(LgiGuardWrapper, 1);
	w->type_storage = g_ptr_array_new_with_free_func(g_free);
	w->original_cif = cif;
	w->cif = *cif;
	w->cif.rtype = guard_copy_type(w, cif->rtype);
	w->cif.arg_types = g_new(ffi_type *, cif->nargs);
	g_ptr_array_add(w->type_storage, w->cif.arg_types);
	for (unsigned int i = 0; i < cif->nargs; i++)
		w->cif.arg_types[i] = guard_copy_type(w, cif->arg_types[i]);

	w->real_fn = fun;
	w->real_user_data = user_data;
	w->generation = g_atomic_int_get(&lgi_guard_generation);
	ffi_status status = real_ffi_prep(closure, &w->cif, lgi_guard_callback, w, codeloc);
	if (status != FFI_OK) {
		guard_wrapper_free(w);
		return status;
	}

	g_atomic_int_add(&lgi_guard_wrapped, 1);
	g_mutex_lock(&live_lock);
	if (!live_closures)
		live_closures = g_hash_table_new_full(NULL, NULL, NULL, guard_wrapper_free);
	g_hash_table_insert(live_closures, closure, w);
	g_mutex_unlock(&live_lock);

	return status;
}

static void (*real_ffi_closure_free)(void *) = NULL;

__asm__(".symver ffi_closure_free_impl,ffi_closure_free@@LIBFFI_CLOSURE_8.0");

/* lgi_closure_destroy() frees each closure here, with the same address it
 * passed to ffi_prep_closure_loc, which is what makes the live set exact.
 * Closures it allocated but never prepared are not in the table. */
void
ffi_closure_free_impl(void *closure)
{
	if (!real_ffi_closure_free)
		*(void **)&real_ffi_closure_free = guard_resolve("ffi_closure_free");

	g_mutex_lock(&live_lock);
	if (live_closures)
		g_hash_table_remove(live_closures, closure);
	g_mutex_unlock(&live_lock);

	real_ffi_closure_free(closure);
}
