#include "celg_internal.h"

static bool valid_group_policy(celg_group_overlap_policy policy)
{
    return policy == CELG_GROUP_OVERLAP_INHERIT ||
           policy == CELG_GROUP_OVERLAP_LATER_WINS ||
           policy == CELG_GROUP_OVERLAP_EARLIER_WINS;
}

celg_group_desc celg_group_desc_default(void)
{
    celg_group_desc desc = {
        .bounds = {0, 0, 0, 0},
        .layer = 0,
        .visible = true,
        .opaque = false,
        .layout_mode = CELG_LAYOUT_CELL_SNAP,
        .wrap_mode = CELG_WRAP_NONE,
        .tag = 0u,
        .overlap_policy = CELG_GROUP_OVERLAP_INHERIT
    };
    return desc;
}

celg_status celg_group_create(
    celg_grid *grid,
    const celg_group_desc *desc,
    celg_group_id *out_id
)
{
    if (out_id != NULL) {
        *out_id = CELG_GROUP_NONE;
    }
    if (grid == NULL || desc == NULL || !celg_internal_valid_bounds(desc->bounds) ||
        !celg_internal_valid_layout_mode(desc->layout_mode) ||
        !celg_internal_valid_wrap_mode(desc->wrap_mode) ||
        !valid_group_policy(desc->overlap_policy)) {
        return CELG_ERR_INVALID_ARG;
    }

    if (grid->group_free == 0u && grid->group_used == grid->group_capacity) {
        celg_group_slot *grown = celg_internal_grow(
            &grid->allocator, grid->groups, &grid->group_capacity, sizeof *grid->groups);
        if (grown == NULL) {
            return CELG_ERR_OUT_OF_MEMORY;
        }
        grid->groups = grown;
    }

    const uint64_t order_seq = celg_internal_next_seq(grid);
    uint32_t index = grid->group_free;
    uint32_t generation = 1u;
    if (index != 0u) {
        generation = grid->groups[index - 1u].generation;
        grid->group_free = grid->groups[index - 1u].next_free;
    } else {
        index = ++grid->group_used;
    }

    grid->groups[index - 1u] = (celg_group_slot){
        .generation = generation,
        .alive = true,
        .visible = desc->visible,
        .opaque = desc->opaque,
        .layer = desc->layer,
        .bounds = desc->bounds,
        .layout_mode = desc->layout_mode,
        .wrap_mode = desc->wrap_mode,
        .order_seq = order_seq,
        .tag = desc->tag,
        .overlap_policy = desc->overlap_policy
    };
    ++grid->group_count;
    if (out_id != NULL) {
        *out_id = celg_internal_group_id(grid, index);
    }
    return CELG_OK;
}

celg_status celg_group_clear_chunks(celg_grid *grid, celg_group_id id)
{
    if (grid == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_group_slot *group = celg_internal_group(grid, id);
    if (group == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    for (uint32_t i = grid->chunk_used; i > 0u && group->chunk_count > 0u; --i) {
        const celg_chunk_slot *chunk = &grid->chunks[i - 1u];
        if (chunk->alive && celg_group_id_eq(chunk->group, id)) {
            celg_internal_release_chunk(grid, i);
        }
    }
    return CELG_OK;
}

celg_status celg_group_destroy(celg_grid *grid, celg_group_id id)
{
    const celg_status status = celg_group_clear_chunks(grid, id);
    if (status != CELG_OK) {
        return status;
    }
    celg_group_slot *group = celg_internal_group(grid, id);
    group->alive = false;
    group->generation = celg_internal_next_generation(group->generation);
    group->next_free = grid->group_free;
    grid->group_free = id.index;
    --grid->group_count;
    if (celg_group_id_eq(grid->modal_group, id)) {
        grid->modal_group = CELG_GROUP_NONE;
    }
    return CELG_OK;
}

bool celg_group_is_valid(const celg_grid *grid, celg_group_id id)
{
    return grid != NULL && celg_internal_group(grid, id) != NULL;
}

celg_status celg_group_get_info(
    const celg_grid *grid,
    celg_group_id id,
    celg_group_info *out_info
)
{
    if (grid == NULL || out_info == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_group_slot *group = celg_internal_group(grid, id);
    if (group == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    *out_info = (celg_group_info){
        .id = id,
        .bounds = group->bounds,
        .effective_bounds = celg_internal_effective_bounds(grid, group->bounds),
        .layer = group->layer,
        .visible = group->visible,
        .opaque = group->opaque,
        .layout_mode = group->layout_mode,
        .wrap_mode = group->wrap_mode,
        .order_seq = group->order_seq,
        .tag = group->tag,
        .chunk_count = group->chunk_count,
        .overlap_policy = group->overlap_policy
    };
    return CELG_OK;
}

/* Shared preamble of the setters. */
static celg_status find_group(celg_grid *grid, celg_group_id id, celg_group_slot **out_group)
{
    if (grid == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_group = celg_internal_group(grid, id);
    return *out_group != NULL ? CELG_OK : CELG_ERR_INVALID_HANDLE;
}

celg_status celg_group_set_bounds(celg_grid *grid, celg_group_id id, celg_rect_i32 bounds)
{
    celg_group_slot *group = NULL;
    if (!celg_internal_valid_bounds(bounds)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->bounds = bounds;
    }
    return status;
}

celg_status celg_group_set_layer(celg_grid *grid, celg_group_id id, int32_t layer)
{
    celg_group_slot *group = NULL;
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->layer = layer;
    }
    return status;
}

celg_status celg_group_set_visible(celg_grid *grid, celg_group_id id, bool visible)
{
    celg_group_slot *group = NULL;
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->visible = visible;
    }
    return status;
}

celg_status celg_group_set_opaque(celg_grid *grid, celg_group_id id, bool opaque)
{
    celg_group_slot *group = NULL;
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->opaque = opaque;
    }
    return status;
}

celg_status celg_group_set_layout_mode(
    celg_grid *grid,
    celg_group_id id,
    celg_layout_mode layout_mode
)
{
    celg_group_slot *group = NULL;
    if (!celg_internal_valid_layout_mode(layout_mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->layout_mode = layout_mode;
    }
    return status;
}

celg_status celg_group_set_wrap_mode(celg_grid *grid, celg_group_id id, celg_wrap_mode wrap_mode)
{
    celg_group_slot *group = NULL;
    if (!celg_internal_valid_wrap_mode(wrap_mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->wrap_mode = wrap_mode;
    }
    return status;
}

celg_status celg_group_set_overlap_policy(
    celg_grid *grid,
    celg_group_id id,
    celg_group_overlap_policy policy
)
{
    celg_group_slot *group = NULL;
    if (!valid_group_policy(policy)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->overlap_policy = policy;
    }
    return status;
}

celg_status celg_group_bring_to_front(celg_grid *grid, celg_group_id id)
{
    celg_group_slot *group = NULL;
    const celg_status status = find_group(grid, id, &group);
    if (status == CELG_OK) {
        group->order_seq = celg_internal_next_seq(grid);
    }
    return status;
}

size_t celg_grid_group_count(const celg_grid *grid)
{
    return grid != NULL ? grid->group_count : 0u;
}

celg_status celg_grid_get_groups(
    const celg_grid *grid,
    celg_group_id *out_ids,
    size_t capacity,
    size_t *out_total
)
{
    if (grid == NULL || (out_ids == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    size_t written = 0u;
    for (uint32_t i = 1u; i <= grid->group_used && written < capacity; ++i) {
        if (grid->groups[i - 1u].alive) {
            out_ids[written++] = celg_internal_group_id(grid, i);
        }
    }
    return celg_internal_array_status(out_ids, capacity, grid->group_count, out_total);
}
