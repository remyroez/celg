#include <celg/celg.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

int main()
{
    return celg_version_packed() > 0 && SDL_GetVersion() > 0 && TTF_Version() > 0 ? 0 : 1;
}
