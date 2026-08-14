#include "wallpaper_surface.h"

bool wallpaper_surface_render(
    wallpaper_surface_t *surface,
    const wallpaper_surface_render_t *render)
{
    return surface != NULL && render != NULL;
}

bool wallpaper_surface_slide(
    wallpaper_surface_t *surface, int8_t direction)
{
    return surface != NULL && (direction == -1 || direction == 1);
}

void wallpaper_surface_set_obscured(
    wallpaper_surface_t *surface, bool obscured)
{
    if (surface != NULL) {
        surface->obscured = obscured;
    }
}
