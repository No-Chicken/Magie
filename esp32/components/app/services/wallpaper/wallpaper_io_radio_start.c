#include "wallpaper_io_radio_start.h"

#include <string.h>

wallpaper_io_radio_start_result_t wallpaper_io_radio_start_execute(
    const wallpaper_owner_store_t *owner_store,
    const wallpaper_io_radio_start_port_t *port,
    uint64_t session_epoch,
    wallpaper_io_radio_start_output_t *output)
{
    if (output == NULL) {
        return WALLPAPER_IO_RADIO_START_STORAGE_ERROR;
    }
    memset(output, 0, sizeof(*output));
    const wallpaper_owner_store_status_t owner_status =
        wallpaper_owner_store_status(owner_store);
    if (owner_status == WALLPAPER_OWNER_STORE_UNUSABLE) {
        return WALLPAPER_IO_RADIO_START_STORAGE_ERROR;
    }
    if (port == NULL || port->random == NULL ||
        port->is_current == NULL ||
        port->before_advertising == NULL ||
        port->start_advertising == NULL ||
        port->stop_advertising == NULL) {
        return WALLPAPER_IO_RADIO_START_TRANSPORT_ERROR;
    }
    if (!port->is_current(port->ctx)) {
        return WALLPAPER_IO_RADIO_START_STALE;
    }

    output->pairing = owner_status == WALLPAPER_OWNER_STORE_UNOWNED;
    if (output->pairing) {
        output->passkey = port->random(port->ctx) % UINT32_C(1000000);
    }
    port->before_advertising(port->ctx);
    if (!port->is_current(port->ctx)) {
        return WALLPAPER_IO_RADIO_START_STALE;
    }
    if (!port->start_advertising(
            port->ctx, output->pairing, output->passkey,
            session_epoch)) {
        port->stop_advertising(port->ctx);
        return WALLPAPER_IO_RADIO_START_TRANSPORT_ERROR;
    }
    return WALLPAPER_IO_RADIO_START_OK;
}
