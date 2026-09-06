#include "wallpaper_io_auth_loss.h"

bool wallpaper_io_auth_loss_apply(
    const wallpaper_io_auth_loss_port_t *port,
    const uint8_t *identity, uint8_t identity_length)
{
    if (port == NULL || port->transfer == NULL ||
        port->publish_aborted == NULL ||
        port->release_transfer_owner == NULL ||
        port->refresh_storage_info == NULL) {
        return false;
    }
    wallpaper_status_frame_t status;
    if (!wallpaper_transfer_service_authentication_failed(
            port->transfer, identity, identity_length, &status)) {
        return false;
    }
    port->publish_aborted(port->ctx, &status);
    port->release_transfer_owner(port->ctx);
    port->refresh_storage_info(port->ctx);
    return true;
}
