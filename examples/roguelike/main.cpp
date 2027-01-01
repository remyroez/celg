#include <celg/celg.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

int main()
{
    const celg_grid_config config = celg_grid_config_default();
    celg_grid *grid = nullptr;
    const bool core_ok = celg_grid_create(&config, &grid) == CELG_OK;
    celg_grid_destroy(grid);

    return core_ok && SDL_GetVersion() > 0 && TTF_Version() > 0 ? 0 : 1;
}
