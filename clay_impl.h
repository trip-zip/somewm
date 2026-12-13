#pragma once
#include "clay.h"

struct clay_capacity {
    int32_t elements, capacity, map, freeIds, transitions;
};
struct clay_capacity clay_capacity(void);
/* Inspect borrowed payloads in the current context after Clay_EndLayout. */
bool clay_references_memory(const void *memory, size_t size, uintptr_t mask);

bool clay_declaration_full(void);
bool clay_capacity_failed(void);
bool clay_inspector_fits(int *elements, int *strings);
bool clay_inspector_duplicate(int first_inspector_element);

struct clay_transition_baseline {
    uint32_t id;
    Clay_TransitionData state;
};
size_t clay_transition_snapshot(struct clay_transition_baseline **states, size_t *capacity);
bool clay_transition_admit(const struct clay_transition_baseline *states, size_t len);

void clay_scroll_set(Clay_ElementId id, float x, float y);
void clay_clips_begin(int inspector_start, bool inspecting);
Clay_Vector2 clay_scroll_offset(Clay_ElementId id);
void clay_clip_restore(void);
void clay_clip_release(void);
/* Read a non-text element in the current declaration, without solving it. */
void clay_entrances_first(void);
uint32_t clay_entering_id(void);
uint32_t clay_exiting_id(void);
void *clay_transition_record(Clay_TransitionCallbackArguments *arguments, uint32_t *id);
bool clay_transition_target_box(Clay_ElementId id, Clay_BoundingBox *out);
size_t clay_active_transitions(uint32_t *ids, size_t cap);
void clay_reenter(Clay_ElementId id, bool appearing);
void clay_exit_transition(Clay_ElementId id, Clay_TransitionElementConfig transition);
void clay_exit_prepare(Clay_ElementId id, Clay_ElementId slot_id, Clay_ElementId surface_id);
bool clay_exit_info(Clay_ElementId id, float *elapsed, float *duration, void **userdata);
struct clay_root_order {
    uint32_t id;
    int16_t z;
    bool tiled;
};
size_t clay_roots_snapshot(struct clay_root_order **roots, size_t *capacity);
void clay_exit_order_roots(const struct clay_root_order *prev, size_t prev_len,
    const uint32_t *new_tiled_exits, size_t new_tiled_len,
    const uint32_t *live_tiled, size_t live_tiled_len);
bool clay_element_declaration(Clay_ElementId id, Clay_ElementDeclaration *out);
/* The size a text element of this run and font fits to when nothing bounds
 * its width, from the current context's measure cache. */
Clay_Dimensions clay_measure_text(Clay_String text, int32_t font);
/* Borrow the current context's last completed command array for readback. */
Clay_RenderCommandArray clay_render_commands(void);

/* The solved tree as Clay holds it after Clay_EndLayout, for the dump:
 * roots in the order of the command array, each root's element index, and
 * one element by index. Reads only; nothing here declares or solves. */
struct clay_element_view {
	uint32_t id;
	Clay_String name;         /* the id string it was declared with */
	bool text;
	bool floating;
	bool exiting;
    bool entering;
	Clay_ElementDeclaration config;   /* when !text */
	Clay_String text_string;          /* when text */
	uint16_t font;                    /* when text */
	const int32_t *children;
	uint16_t children_len;
};
int32_t clay_root_count(void);
int32_t clay_root_element(int32_t root);
void clay_element_view(int32_t index, struct clay_element_view *out);
