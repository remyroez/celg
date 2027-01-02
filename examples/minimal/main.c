/* The smallest celg host: place two chunks, hit one, move to the other. */
#include <celg/celg.h>

#include <stdio.h>
#include <stdlib.h>

#define TRY(call)                                                              \
    do {                                                                       \
        status = (call);                                                       \
        if (status != CELG_OK) {                                               \
            fprintf(stderr, "%s: %s\n", #call, celg_status_name(status));      \
            goto done;                                                         \
        }                                                                      \
    } while (0)

int main(void)
{
    const celg_grid_config config = celg_grid_config_default(); /* 80x24, 16x16 px */
    celg_grid *grid = NULL;
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_id start, quit;
    celg_hit_result hit;
    celg_nav_result next = {0};
    celg_status status;
    TRY(celg_grid_create(&config, &grid));

    /* What a chunk looks like is up to the host: here, just a label. */
    desc.user_data = "Start";
    desc.user_data_size = sizeof "Start";
    desc.cell_rect = (celg_rect_i32){2, 1, 5, 1};
    TRY(celg_chunk_create(grid, &desc, &start));
    desc.user_data = "Quit";
    desc.user_data_size = sizeof "Quit";
    desc.cell_rect = (celg_rect_i32){10, 1, 4, 1};
    TRY(celg_chunk_create(grid, &desc, &quit));

    TRY(celg_hit_test_pixel(grid, 40.0f, 20.0f, &hit)); /* A mouse position */
    TRY(celg_nav_move_chunk(grid, start, CELG_DIR_E, NULL, &next)); /* Right key */
    if (!celg_chunk_id_eq(hit.chunk, start) || !next.found ||
        !celg_chunk_id_eq(next.chunk, quit)) {
        fputs("unexpected result\n", stderr);
        status = CELG_ERR_INVALID_HANDLE;
        goto done;
    }
    printf("clicked %s, moved right to %s\n",
           (const char *)celg_chunk_user_data(grid, hit.chunk, NULL),
           (const char *)celg_chunk_user_data(grid, next.chunk, NULL));
done:
    celg_grid_destroy(grid);
    return status == CELG_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}
