/* Clay upstream pin e6cc36941ab2af5d81107617039d6f527a1c660b.
 * Pin provenance and application readback helpers: third_party/README.clay.md. */

/* The single production translation unit that compiles Clay itself. Clay is a
 * header-only library: every other production file includes clay.h for the
 * declarations, and CLAY_IMPLEMENTATION is defined here and nowhere else. */

#define CLAY_IMPLEMENTATION
/* The pinned clay.h defines non-static functions with no prior prototype. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#include "clay.h"
#pragma GCC diagnostic pop

#include "clay_impl.h"
#include <limits.h>
#include <string.h>
#include <stdlib.h>

Clay_Dimensions clay_measure_text(Clay_String text, int32_t font)
{
    Clay_TextElementConfig config = {.fontId = (uint16_t)font};
    Clay__MeasureTextCacheItem *measured;
    int32_t lines = 0;

    if (text.length == 0) return (Clay_Dimensions){0};
    measured = Clay__MeasureTextCached(&text, &config);
    /* Unbounded, the wrap pass only breaks at newlines, one line each and
     * none after a trailing one; every line is the run's height
     * (clay.h:2589-2636). */
    for (int32_t i = 0; i < text.length; i++)
        lines += text.chars[i] == '\n';
    if (text.chars[text.length - 1] != '\n') lines++;
    return (Clay_Dimensions){measured->unwrappedDimensions.width,
        measured->unwrappedDimensions.height * lines};
}

struct clay_capacity clay_capacity(void)
{
    Clay_Context *c = Clay_GetCurrentContext();
    return (struct clay_capacity){c->layoutElements.length, c->maxElementCount,
        c->layoutElementsHashMapInternal.length, c->layoutElementsHashMapFreeList.length,
        c->transitionDatas.length};
}

bool clay_references_memory(const void *memory, size_t size, uintptr_t mask)
{
    if (!memory || !size) return false;
    Clay_Context *c = Clay_GetCurrentContext();
    uintptr_t begin = (uintptr_t)memory;
    /* After EndLayout the active array includes exiting subtrees. Clay's
     * arena-tail clones borrow the same payloads as those active elements. */
    for (int32_t i = 0; i < c->layoutElements.length; i++) {
        Clay_LayoutElement *element = &c->layoutElements.internalArray[i];
        uintptr_t pointers[2] = {0};
        if (element->isTextElement) pointers[0] = (uintptr_t)element->textElementData.text.chars;
        else {
            pointers[0] = (uintptr_t)element->config.image.imageData;
            pointers[1] = (uintptr_t)element->config.custom.customData;
        }
        for (int j = 0; j < 2; j++)
            if ((pointers[j] & mask) >= begin && (pointers[j] & mask) - begin < size) return true;
    }
    return false;
}

/* Declarations reuse scrolling state by identity, but host clips must not
 * occupy records needed by a newly declared scroll container. Keep the old
 * records outside Clay while the current declarations claim their budget. */
static Clay__ScrollContainerDataInternal previous_scrolls[100];
static int previous_scrolls_len;

void clay_clips_begin(int inspector_start, bool inspecting)
{
    Clay_Context *c = Clay_GetCurrentContext();
    previous_scrolls_len = c->scrollContainerDatas.length;
    memcpy(previous_scrolls, c->scrollContainerDatas.internalArray,
        previous_scrolls_len * sizeof(*previous_scrolls));
    c->scrollContainerDatas.length = 0;
    for (int i = 0; inspecting && i < previous_scrolls_len; i++) {
        Clay__ScrollContainerDataInternal *s = &previous_scrolls[i];
        if (inspector_start > 0 && s->layoutElement >= c->layoutElements.internalArray + inspector_start)
            Clay__ScrollContainerDataInternalArray_Add(&c->scrollContainerDatas, *s);
    }
}

Clay_Vector2 clay_scroll_offset(Clay_ElementId id)
{
    for (int i = 0; i < previous_scrolls_len; i++)
        if (previous_scrolls[i].elementId == id.id)
            return previous_scrolls[i].scrollPosition;
    return (Clay_Vector2){0};
}

void clay_clip_restore(void)
{
    Clay_Context *c = Clay_GetCurrentContext();
    Clay_LayoutElement *element = Clay__GetOpenLayoutElement();
    for (int i = 0; i < c->scrollContainerDatas.length; i++) {
        Clay__ScrollContainerDataInternal *s = &c->scrollContainerDatas.internalArray[i];
        if (s->elementId != element->id) continue;
        for (int j = 0; j < previous_scrolls_len; j++) {
            if (previous_scrolls[j].elementId != element->id) continue;
            *s = previous_scrolls[j];
            s->layoutElement = element;
            s->openThisFrame = true;
            return;
        }
    }
}

/* A cut node clips without scrolling. Its clip config alone drives sizing
 * and the scissor (clay.h:1894, 2406, 2823); the record Clay added when it
 * was configured is only scroll state, so give it back at once. */
void clay_clip_release(void)
{
    Clay_Context *c = Clay_GetCurrentContext();
    Clay_LayoutElement *element = Clay__GetOpenLayoutElement();
    for (int i = 0; i < c->scrollContainerDatas.length; i++) {
        if (c->scrollContainerDatas.internalArray[i].layoutElement != element) continue;
        Clay__ScrollContainerDataInternalArray_RemoveSwapback(&c->scrollContainerDatas, i);
        return;
    }
}

bool clay_declaration_full(void)
{
    Clay_Context *c = Clay_GetCurrentContext();
    return c->layoutElements.length >= c->layoutElements.capacity - 1;
}

bool clay_capacity_failed(void)
{
    Clay_BooleanWarnings w = Clay_GetCurrentContext()->booleanWarnings;
    return w.maxElementsExceeded || w.hashMapCapacityExceeded
        || w.maxTextMeasureCacheExceeded || w.maxRenderCommandsExceeded;
}

bool clay_inspector_fits(int *elements, int *strings)
{
    Clay_Context *c = Clay_GetCurrentContext();
    /* Budget eighteen elements and twenty integer-string bytes per authored
     * element, with a fixed reserve for the panel and selected details.
     * Existing element strings are borrowed by the inspector. */
    *elements = 18 * c->layoutElements.length + 2048;
    *strings = 20 * c->layoutElements.length + 2048;
    int live = c->layoutElementsHashMapInternal.length - c->layoutElementsHashMapFreeList.length;
    return *elements < c->maxElementCount
        && *strings < c->dynamicStringData.capacity
        && live + *elements < c->maxElementCount;
}

bool clay_inspector_duplicate(int first_inspector_element)
{
    Clay_Context *c = Clay_GetCurrentContext();
    if (first_inspector_element <= 0 || c->layoutElements.length <= first_inspector_element) return false;
    Clay_LayoutElement *last = &c->layoutElements.internalArray[c->layoutElements.length - 1];
    Clay_LayoutElementHashMapItem *old = Clay__GetHashMapItem(last->id);
    return old != &Clay_LayoutElementHashMapItem_DEFAULT && old->layoutElement
        && old->layoutElement >= c->layoutElements.internalArray + first_inspector_element
        && old->layoutElement < c->layoutElements.internalArray + c->layoutElements.length;
}

Clay_RenderCommandArray
clay_render_commands(void)
{
	return Clay_GetCurrentContext()->renderCommands;
}

bool
clay_element_declaration(Clay_ElementId id, Clay_ElementDeclaration *out)
{
	Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(id.id);
	if (item == &Clay_LayoutElementHashMapItem_DEFAULT
			|| item->generation != Clay_GetCurrentContext()->generation + 1
			|| !item->layoutElement || item->layoutElement->isTextElement)
		return false;
	*out = item->layoutElement->config;
	return true;
}

size_t
clay_transition_snapshot(struct clay_transition_baseline **states, size_t *capacity)
{
    Clay_Context *context = Clay_GetCurrentContext();
    size_t needed = (size_t)context->layoutElementsHashMapInternal.length;
    if (needed > *capacity) {
        void *next = realloc(*states, needed * sizeof(**states));
        if (!next) return 0;
        *states = next;
        *capacity = needed;
    }
    size_t len = 0;
    for (int32_t i = 0; i < context->layoutElementsHashMapInternal.length; i++) {
        Clay_LayoutElementHashMapItem *item = &context->layoutElementsHashMapInternal.internalArray[i];
        if (item->generation != context->generation + 1 || !item->layoutElement || item->layoutElement->isTextElement)
            continue;
        Clay_ElementDeclaration *config = &item->layoutElement->config;
        (*states)[len++] = (struct clay_transition_baseline){item->elementId.id,
            {item->boundingBox, config->backgroundColor, config->overlayColor, config->border.color, config->border.width}};
    }
    return len;
}

bool
clay_transition_admit(const struct clay_transition_baseline *states, size_t len)
{
    Clay_Context *context = Clay_GetCurrentContext();
    Clay_ElementId id = {.id = Clay__GetOpenLayoutElement()->id};
    for (int32_t i = 0; i < context->transitionDatas.length; i++)
        if (context->transitionDatas.internalArray[i].elementId == id.id) return true;
    if (context->transitionDatas.length >= context->transitionDatas.capacity) return false;
    for (size_t i = 0; i < len; i++) {
        if (states[i].id != id.id) continue;
        Clay_LayoutElement *parent = Clay__GetParentElement();
        Clay__TransitionDataInternalArray_Add(&context->transitionDatas, (Clay__TransitionDataInternal){
            .elementId = id.id, .parentId = parent->id,
            .initialState = states[i].state, .currentState = states[i].state, .targetState = states[i].state,
        });
        break;
    }
    return true;
}

/* The record of the running callback is the one whose current state the
 * arguments point at. One scan serves the element id, the owner metadata and
 * the first exit callback. */
void *
clay_transition_record(Clay_TransitionCallbackArguments *arguments, uint32_t *id)
{
    Clay_Context *context = Clay_GetCurrentContext();
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *record = &context->transitionDatas.internalArray[i];
        if (&record->currentState != arguments->current) continue;
        if (arguments->transitionState == CLAY_TRANSITION_STATE_EXITING && arguments->elapsedTime == 0) {
            record->initialState = record->currentState;
            arguments->initial = record->initialState;
            /* Clay lays an exiting element out at the next sibling's offset
             * (clay.h:3176). Position among the active properties keeps the
             * box the exit started from, moved only by a slide. */
            record->activeProperties |= CLAY_TRANSITION_PROPERTY_POSITION;
            arguments->properties |= CLAY_TRANSITION_PROPERTY_POSITION;
        }
        *id = record->elementId;
        return record->elementThisFrame->config.userData;
    }
    *id = 0;
    return NULL;
}

bool
clay_transition_target_box(Clay_ElementId id, Clay_BoundingBox *out)
{
    Clay_Context *context = Clay_GetCurrentContext();
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *record = &context->transitionDatas.internalArray[i];
        if (record->elementId != id.id) continue;
        *out = record->targetState.boundingBox;
        return true;
    }
    return false;
}

/* Returns how many records are active and writes the first cap ids. */
size_t
clay_active_transitions(uint32_t *ids, size_t cap)
{
    Clay_Context *context = Clay_GetCurrentContext();
    size_t len = 0;
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *record = &context->transitionDatas.internalArray[i];
        if (record->state == CLAY_TRANSITION_STATE_IDLE) continue;
        if (len < cap) ids[len] = record->elementId;
        len++;
    }
    return len;
}

static int32_t enter_cursor;

void
clay_entrances_first(void)
{
    Clay_Context *context = Clay_GetCurrentContext();
    Clay__TransitionDataInternal *records = context->transitionDatas.internalArray;
    int32_t first = 0;
    enter_cursor = 0;
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(records[i].elementId);
        if (item->generation != context->generation + 1 || !item->appearedThisFrame
                || !item->layoutElement || !item->layoutElement->config.transition.handler
                || !item->layoutElement->config.transition.enter.setInitialState)
            continue;
        Clay__TransitionDataInternal entering = records[i];
        memmove(&records[first + 1], &records[first], (size_t)(i - first) * sizeof(*records));
        records[first++] = entering;
    }
}

uint32_t
clay_entering_id(void)
{
    Clay_Context *context = Clay_GetCurrentContext();
    while (enter_cursor < context->transitionDatas.length) {
        Clay__TransitionDataInternal *record = &context->transitionDatas.internalArray[enter_cursor++];
        Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(record->elementId);
        Clay_LayoutElementHashMapItem *parent = Clay__GetHashMapItem(record->parentId);
        Clay_TransitionElementConfig *tr = &record->elementThisFrame->config.transition;
        if (item->appearedThisFrame && tr->enter.setInitialState
                && !(parent->appearedThisFrame
                    && tr->enter.trigger == CLAY_TRANSITION_ENTER_SKIP_ON_FIRST_PARENT_FRAME))
            return record->elementId;
    }
    return 0;
}

uint32_t
clay_exiting_id(void)
{
    Clay_Context *context = Clay_GetCurrentContext();
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *record = &context->transitionDatas.internalArray[i];
        if (record->state != CLAY_TRANSITION_STATE_EXITING) continue;
        Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(record->elementId);
        if (item->generation <= context->generation) return record->elementId;
    }
    return 0;
}

void
clay_reenter(Clay_ElementId id, bool appearing)
{
    Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(id.id);
    if (item == &Clay_LayoutElementHashMapItem_DEFAULT) return;
    if (appearing) item->appearedThisFrame = true;
    Clay_Context *context = Clay_GetCurrentContext();
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *data = Clay__TransitionDataInternalArray_Get(&context->transitionDatas, i);
        if (data->elementId == id.id) data->elapsedTime = 0;
    }
}

void
clay_exit_transition(Clay_ElementId id, Clay_TransitionElementConfig transition)
{
    Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(id.id);
    if (item == &Clay_LayoutElementHashMapItem_DEFAULT
            || item->generation != Clay_GetCurrentContext()->generation + 1
            || !item->layoutElement || item->layoutElement->isTextElement)
        return;
    item->layoutElement->config.transition = transition;
    Clay_Context *context = Clay_GetCurrentContext();
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *data = Clay__TransitionDataInternalArray_Get(&context->transitionDatas, i);
        if (data->elementId != id.id) continue;
        data->elementThisFrame->config.transition = transition;
        data->transitionOut = transition.exit.setFinalState != NULL;
    }
}

static Clay_LayoutElement *
tail_find_element(Clay_Context *context, Clay_LayoutElement *el, uint32_t target_id)
{
    if (!el || el->isTextElement) return NULL;
    if (el->id == target_id) return el;
    for (int32_t j = 0; j < el->children.length; j++) {
        int32_t idx = el->children.elements[j];
        if (idx < 0 || idx >= context->layoutElements.capacity) continue;
        Clay_LayoutElement *found = tail_find_element(context,
            &context->layoutElements.internalArray[idx], target_id);
        if (found) return found;
    }
    return NULL;
}

static void
tail_bounds_walk(Clay_Context *context, Clay_LayoutElement *el,
    int32_t *min_el, int32_t *min_child)
{
    if (!el) return;
    int32_t idx = (int32_t)(el - context->layoutElements.internalArray);
    if (idx >= context->layoutElements.length && idx < *min_el)
        *min_el = idx;
    if (el->isTextElement || !el->children.length || !el->children.elements)
        return;
    int32_t cidx = (int32_t)(el->children.elements - context->layoutElementChildren.internalArray);
    if (cidx >= context->layoutElementChildren.length && cidx < *min_child)
        *min_child = cidx;
    for (int32_t j = 0; j < el->children.length; j++) {
        int32_t child = el->children.elements[j];
        if (child >= context->layoutElements.length && child < context->layoutElements.capacity)
            tail_bounds_walk(context, &context->layoutElements.internalArray[child],
                min_el, min_child);
    }
}

/* Detach an exiting client to the root at its last box, and fold its
 * prior-frame floating surface leaf into its cloned slot so Clay carries it
 * across every exit frame. */
void
clay_exit_prepare(Clay_ElementId id, Clay_ElementId slot_id, Clay_ElementId surface_id)
{
    Clay_Context *context = Clay_GetCurrentContext();
    Clay__TransitionDataInternal *data = NULL;
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *cand = &context->transitionDatas.internalArray[i];
        if (cand->elementId == id.id) { data = cand; break; }
    }
    if (!data || !data->transitionOut || !data->elementThisFrame) return;
    Clay_LayoutElementHashMapItem *surface_item = surface_id.id
        ? Clay__GetHashMapItem(surface_id.id) : &Clay_LayoutElementHashMapItem_DEFAULT;
    bool has_surface = surface_item != &Clay_LayoutElementHashMapItem_DEFAULT
        && surface_item->generation == context->generation + 1
        && surface_item->layoutElement && !surface_item->layoutElement->isTextElement;
    Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(id.id);
    if (item != &Clay_LayoutElementHashMapItem_DEFAULT) {
        Clay_FloatingElementConfig *fl = &data->elementThisFrame->config.floating;
        int16_t z = fl->attachTo != CLAY_ATTACH_TO_NONE ? fl->zIndex
            : has_surface ? surface_item->layoutElement->config.floating.zIndex : 0;
        *fl = (Clay_FloatingElementConfig){
            .offset = {item->boundingBox.x, item->boundingBox.y},
            .parentId = Clay__HashString(CLAY_STRING("Clay__RootContainer"), 0).id,
            .zIndex = z,
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
            .clipTo = CLAY_CLIP_TO_NONE,
        };
    }
    if (!slot_id.id || !has_surface) return;
    Clay_LayoutElement *slot = tail_find_element(context, data->elementThisFrame, slot_id.id);
    if (!slot) return;
    for (int32_t j = 0; j < slot->children.length; j++) {
        int32_t child = slot->children.elements[j];
        if (child >= 0 && child < context->layoutElements.capacity
                && context->layoutElements.internalArray[child].id == surface_id.id)
            return;
    }
    int32_t min_el = context->layoutElements.capacity;
    int32_t min_child = context->layoutElementChildren.capacity;
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *other = &context->transitionDatas.internalArray[i];
        if (other->transitionOut && other->elementThisFrame)
            tail_bounds_walk(context, other->elementThisFrame, &min_el, &min_child);
    }
    int32_t dest_el = min_el - 1;
    int32_t need_children = (int32_t)slot->children.length + 1;
    int32_t dest_child = min_child - need_children;
    if (dest_el <= context->layoutElements.length
            || dest_child <= context->layoutElementChildren.length)
        return;
    int32_t surface_idx = (int32_t)(surface_item->layoutElement - context->layoutElements.internalArray);
    Clay_LayoutElement *copy = &context->layoutElements.internalArray[dest_el];
    *copy = *surface_item->layoutElement;
    copy->config.floating = (Clay_FloatingElementConfig){0};
    copy->config.transition = (Clay_TransitionElementConfig){0};
    copy->config.layout.sizing = (Clay_Sizing){
        CLAY_SIZING_GROW(0, CLAY__MAXFLOAT), CLAY_SIZING_GROW(0, CLAY__MAXFLOAT)};
    copy->children = (Clay__LayoutElementChildren){0};
    copy->floatingChildrenCount = 0;
    context->layoutElementIdStrings.internalArray[dest_el] =
        context->layoutElementIdStrings.internalArray[surface_idx];
    context->layoutElementClipElementIds.internalArray[dest_el] = 0;
    for (int32_t j = 0; j < slot->children.length; j++)
        context->layoutElementChildren.internalArray[dest_child + j] = slot->children.elements[j];
    context->layoutElementChildren.internalArray[dest_child + slot->children.length] = dest_el;
    slot->children.elements = &context->layoutElementChildren.internalArray[dest_child];
    slot->children.length = (uint16_t)need_children;
}

bool
clay_exit_info(Clay_ElementId id, float *elapsed, float *duration, void **userdata)
{
    Clay_Context *context = Clay_GetCurrentContext();
    Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(id.id);
    if (item == &Clay_LayoutElementHashMapItem_DEFAULT
            || item->generation > context->generation)
        return false;
    for (int32_t i = 0; i < context->transitionDatas.length; i++) {
        Clay__TransitionDataInternal *data = &context->transitionDatas.internalArray[i];
        if (data->elementId != id.id) continue;
        if (!data->transitionOut || !data->elementThisFrame
                || !data->elementThisFrame->config.transition.exit.setFinalState)
            return false;
        if (elapsed)
            *elapsed = data->state == CLAY_TRANSITION_STATE_EXITING ? data->elapsedTime : 0.0f;
        if (duration)
            *duration = data->elementThisFrame->config.transition.duration;
        if (userdata)
            *userdata = data->elementThisFrame->config.userData;
        return true;
    }
    return false;
}

size_t
clay_roots_snapshot(struct clay_root_order **roots, size_t *capacity)
{
    Clay_Context *context = Clay_GetCurrentContext();
    size_t count = (size_t)context->layoutElementTreeRoots.length;
    if (count > *capacity) {
        struct clay_root_order *grown = realloc(*roots, count * sizeof(*grown));
        if (!grown) return 0;
        *roots = grown;
        *capacity = count;
    }
    for (size_t i = 0; i < count; i++) {
        Clay__LayoutElementTreeRoot *r =
            Clay__LayoutElementTreeRootArray_Get(&context->layoutElementTreeRoots, (int32_t)i);
        Clay_LayoutElement *el =
            Clay_LayoutElementArray_Get(&context->layoutElements, r->layoutElementIndex);
        (*roots)[i] = (struct clay_root_order){.id = el->id, .z = r->zIndex, .tiled = false};
    }
    return count;
}

static bool
id_in_list(uint32_t id, const uint32_t *list, size_t len)
{
    for (size_t i = 0; i < len; i++)
        if (list[i] == id) return true;
    return false;
}

static int
prev_root_index(const struct clay_root_order *prev, size_t prev_len, uint32_t id, int16_t z)
{
    for (size_t i = 0; i < prev_len; i++)
        if (prev[i].id == id && prev[i].z == z)
            return (int)i;
    return -1;
}

/* Restore each exiting root's within-band position in layoutElementTreeRoots
 * before Clay's render-command pass runs. Clay appends exiting roots at the
 * end of the array, which places them after every live root in the same band. */
void
clay_exit_order_roots(const struct clay_root_order *prev, size_t prev_len,
    const uint32_t *new_tiled_exits, size_t new_tiled_len,
    const uint32_t *live_tiled, size_t live_tiled_len)
{
    Clay_Context *context = Clay_GetCurrentContext();
    int32_t n = context->layoutElementTreeRoots.length;
    if (n <= 1 || !prev_len) return;

    Clay__LayoutElementTreeRoot *roots = context->layoutElementTreeRoots.internalArray;
    int32_t band_start = 0;
    while (band_start < n) {
        int16_t z = roots[band_start].zIndex;
        int32_t band_end = band_start + 1;
        while (band_end < n && roots[band_end].zIndex == z)
            band_end++;
        int32_t band_len = band_end - band_start;
        if (band_len <= 1) {
            band_start = band_end;
            continue;
        }
        int32_t exit_count = 0;
        for (int32_t i = band_start; i < band_end; i++) {
            Clay_LayoutElement *el = Clay_LayoutElementArray_Get(
                &context->layoutElements, roots[i].layoutElementIndex);
            if (el->exiting) exit_count++;
        }
        if (exit_count == 0) {
            band_start = band_end;
            continue;
        }

        int32_t live_len = band_len - exit_count;
        Clay__LayoutElementTreeRoot *live = malloc((size_t)(live_len ? live_len : 1) * sizeof(*live));
        int *live_rank = malloc((size_t)(live_len ? live_len : 1) * sizeof(*live_rank));
        bool *live_is_tiled = malloc((size_t)(live_len ? live_len : 1) * sizeof(*live_is_tiled));
        struct exit_item {
            Clay__LayoutElementTreeRoot root;
            int rank;
            int tie;
            bool was_tiled;
            int32_t slot;
        } *exits = malloc((size_t)exit_count * sizeof(*exits));
        if (!live || !live_rank || !live_is_tiled || !exits) {
            free(live);
            free(live_rank);
            free(live_is_tiled);
            free(exits);
            band_start = band_end;
            continue;
        }

        int last_tiled_prev = -1;
        for (size_t i = 0; i < prev_len; i++)
            if (prev[i].z == z && prev[i].tiled)
                last_tiled_prev = (int)i;

        int32_t li = 0, ei = 0;
        for (int32_t i = band_start; i < band_end; i++) {
            Clay_LayoutElement *el = Clay_LayoutElementArray_Get(
                &context->layoutElements, roots[i].layoutElementIndex);
            int pidx = prev_root_index(prev, prev_len, el->id, z);
            if (!el->exiting) {
                live[li] = roots[i];
                live_rank[li] = pidx >= 0 ? pidx * 2 : -1;
                live_is_tiled[li] = id_in_list(el->id, live_tiled, live_tiled_len);
                li++;
            } else {
                bool was_tiled = id_in_list(el->id, new_tiled_exits, new_tiled_len);
                int rank;
                if (pidx >= 0)
                    rank = pidx * 2;
                else if (was_tiled && last_tiled_prev >= 0)
                    rank = last_tiled_prev * 2 + 1;
                else
                    rank = INT_MAX;
                exits[ei++] = (struct exit_item){
                    .root = roots[i],
                    .rank = rank,
                    .tie = pidx >= 0 ? pidx : (int)i,
                    .was_tiled = was_tiled,
                };
            }
        }

        for (int32_t i = 1; i < ei; i++) {
            struct exit_item cur = exits[i];
            int32_t j = i;
            while (j > 0 && (exits[j - 1].rank > cur.rank
                    || (exits[j - 1].rank == cur.rank && exits[j - 1].tie > cur.tie))) {
                exits[j] = exits[j - 1];
                j--;
            }
            exits[j] = cur;
        }

        for (int32_t i = 0; i < ei; i++) {
            int32_t slot = -1;
            if (exits[i].rank != INT_MAX) {
                for (int32_t j = 0; j < li; j++) {
                    if (exits[i].was_tiled && live_is_tiled[j])
                        continue;
                    if (live_rank[j] >= 0 && live_rank[j] > exits[i].rank) {
                        slot = j;
                        break;
                    }
                }
                if (slot < 0) {
                    for (int32_t j = li - 1; j >= 0; j--) {
                        if ((exits[i].was_tiled && live_is_tiled[j])
                                || (live_rank[j] >= 0 && live_rank[j] < exits[i].rank)) {
                            slot = j + 1;
                            break;
                        }
                    }
                }
            }
            if (slot < 0) {
                if (exits[i].was_tiled) {
                    slot = 0;
                    while (slot < li && live_is_tiled[slot])
                        slot++;
                } else {
                    slot = li;
                }
            }
            exits[i].slot = slot;
        }

        int32_t out = band_start;
        for (int32_t s = 0; s <= li; s++) {
            for (int32_t i = 0; i < ei; i++)
                if (exits[i].slot == s)
                    roots[out++] = exits[i].root;
            if (s < li)
                roots[out++] = live[s];
        }

        free(live);
        free(live_rank);
        free(live_is_tiled);
        free(exits);
        band_start = band_end;
    }
}

void
clay_scroll_set(Clay_ElementId id, float x, float y)
{
	Clay_ScrollContainerData data = Clay_GetScrollContainerData(id);

	if (data.found)
		*data.scrollPosition = (Clay_Vector2) { x, y };
}

int32_t
clay_root_count(void)
{
	return Clay_GetCurrentContext()->layoutElementTreeRoots.length;
}

int32_t
clay_root_element(int32_t root)
{
	return Clay__LayoutElementTreeRootArray_Get(
		&Clay_GetCurrentContext()->layoutElementTreeRoots, root)->layoutElementIndex;
}

void
clay_element_view(int32_t index, struct clay_element_view *out)
{
	Clay_LayoutElement *el = Clay_LayoutElementArray_Get(
		&Clay_GetCurrentContext()->layoutElements, index);
	Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(el->id);

	*out = (struct clay_element_view) {
		.id = el->id,
		.name = item == &Clay_LayoutElementHashMapItem_DEFAULT
			? (Clay_String) { 0 } : item->elementId.stringId,
		.text = el->isTextElement,
		.exiting = el->exiting,
		.children = el->children.elements,
		.children_len = el->children.length,
	};
	if (el->isTextElement) {
		out->text_string = el->textElementData.text;
		out->font = el->textConfig.fontId;
	} else {
		out->config = el->config;
        if (el->config.transition.handler) {
            Clay_Context *context = Clay_GetCurrentContext();
            for (int32_t i = 0; i < context->transitionDatas.length; i++) {
                Clay__TransitionDataInternal *transition = &context->transitionDatas.internalArray[i];
                if (transition->elementId == el->id) {
                    out->entering = transition->state == CLAY_TRANSITION_STATE_ENTERING;
                    break;
                }
            }
        }
		out->floating = el->config.floating.attachTo != CLAY_ATTACH_TO_NONE;
	}
}
