#include <celg/celg.h>
#include "test_harness.h"

int main(void)
{
    const celg_grid_config config = celg_grid_config_default();
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_grid *grid = NULL;
    celg_chunk_id id = CELG_CHUNK_NONE;
    celg_hit_result hit;

    CELG_CHECK_EQ(CELG_VERSION_MAJOR, 0);
    CELG_CHECK_EQ(CELG_VERSION_MINOR, 4);
    CELG_CHECK_EQ(CELG_VERSION_PATCH, 0);

    CELG_CHECK_EQ(celg_grid_create(&config, &grid), CELG_OK);
    desc.cell_rect = (celg_rect_i32){2, 3, 4, 1};
    CELG_CHECK_EQ(celg_chunk_create(grid, &desc, &id), CELG_OK);
    CELG_CHECK_EQ(celg_hit_test_pixel(grid, 40.0f, 50.0f, &hit), CELG_OK);
    CELG_CHECK_EQ(hit.kind, CELG_HIT_CHUNK);
    CELG_CHECK(celg_chunk_id_eq(hit.chunk, id));
    celg_grid_destroy(grid);
    return EXIT_SUCCESS;
}
