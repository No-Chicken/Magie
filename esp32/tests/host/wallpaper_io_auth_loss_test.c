#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_io_auth_loss.h"

typedef struct {
    unsigned abort_calls;
    unsigned publish_calls;
    unsigned release_calls;
    unsigned refresh_calls;
    unsigned sequence;
    bool reservation_active;
    bool transport_authorized;
    bool abort_succeeds;
} fixture_t;

static bool storage_abort(void *ctx)
{
    fixture_t *fixture = ctx;
    assert(fixture->sequence == 0U);
    fixture->sequence = 1U;
    fixture->abort_calls++;
    if (fixture->abort_succeeds) {
        fixture->reservation_active = false;
    }
    return fixture->abort_succeeds;
}

static void publish_aborted(
    void *ctx, const wallpaper_status_frame_t *status)
{
    fixture_t *fixture = ctx;
    assert(fixture->sequence == 1U);
    assert(!fixture->reservation_active);
    assert(fixture->transport_authorized);
    assert(status->opcode == WALLPAPER_OP_ABORTED);
    assert(status->version == WALLPAPER_PROTOCOL_VERSION_V2);
    fixture->sequence = 2U;
    fixture->publish_calls++;
}

static void release_owner(void *ctx)
{
    fixture_t *fixture = ctx;
    assert(fixture->sequence == 2U);
    fixture->sequence = 3U;
    fixture->release_calls++;
}

static void refresh_storage_info(void *ctx)
{
    fixture_t *fixture = ctx;
    assert(fixture->sequence == 3U);
    fixture->sequence = 4U;
    fixture->refresh_calls++;
}

static wallpaper_transfer_service_t active_service(
    fixture_t *fixture, const uint8_t *owner, uint8_t owner_length)
{
    wallpaper_transfer_service_t service;
    memset(&service, 0, sizeof(service));
    service.wallpaper_open = true;
    service.staging_live = true;
    service.transfer_id = UINT32_C(0x12345678);
    service.negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V2;
    service.owner_identity_length = owner_length;
    memcpy(service.owner_identity, owner, owner_length);
    service.storage.abort = storage_abort;
    service.storage.ctx = fixture;
    return service;
}

static void test_owner_auth_loss_aborts_before_transport_revoke(void)
{
    static const uint8_t owner[] = {1U, 2U, 3U, 4U, 5U, 6U, 7U};
    static const uint8_t other[] = {7U, 6U, 5U, 4U, 3U, 2U, 1U};
    fixture_t fixture = {
        .reservation_active = true,
        .transport_authorized = true,
        .abort_succeeds = true,
    };
    wallpaper_transfer_service_t service = active_service(
        &fixture, owner, sizeof(owner));
    const wallpaper_io_auth_loss_port_t port = {
        .transfer = &service,
        .publish_aborted = publish_aborted,
        .release_transfer_owner = release_owner,
        .refresh_storage_info = refresh_storage_info,
        .ctx = &fixture,
    };

    assert(!wallpaper_io_auth_loss_apply(
        &port, other, sizeof(other)));
    assert(fixture.abort_calls == 0U);
    assert(fixture.reservation_active);
    assert(service.staging_live);

    assert(wallpaper_io_auth_loss_apply(
        &port, owner, sizeof(owner)));
    assert(fixture.abort_calls == 1U);
    assert(fixture.publish_calls == 1U);
    assert(fixture.release_calls == 1U);
    assert(fixture.refresh_calls == 1U);
    assert(fixture.sequence == 4U);
    assert(fixture.transport_authorized);
    assert(!fixture.reservation_active);
    assert(!service.staging_live);

    assert(!wallpaper_io_auth_loss_apply(
        &port, owner, sizeof(owner)));
    assert(fixture.abort_calls == 1U);
    assert(fixture.publish_calls == 1U);
    assert(fixture.release_calls == 1U);
    assert(fixture.refresh_calls == 1U);
}

static void test_abort_failure_keeps_auth_loss_terminal_staging_for_retry(void)
{
    static const uint8_t owner[] = {1U, 2U, 3U, 4U, 5U, 6U, 7U};
    fixture_t fixture = {
        .reservation_active = true,
        .transport_authorized = true,
        .abort_succeeds = false,
    };
    wallpaper_transfer_service_t service = active_service(
        &fixture, owner, sizeof(owner));
    const wallpaper_io_auth_loss_port_t port = {
        .transfer = &service,
        .publish_aborted = publish_aborted,
        .release_transfer_owner = release_owner,
        .refresh_storage_info = refresh_storage_info,
        .ctx = &fixture,
    };

    assert(!wallpaper_io_auth_loss_apply(
        &port, owner, sizeof(owner)));
    assert(fixture.abort_calls == 1U);
    assert(fixture.publish_calls == 0U);
    assert(fixture.release_calls == 0U);
    assert(fixture.refresh_calls == 0U);
    assert(fixture.reservation_active);
    assert(service.staging_live);
}

int main(void)
{
    test_owner_auth_loss_aborts_before_transport_revoke();
    test_abort_failure_keeps_auth_loss_terminal_staging_for_retry();
    puts("WALLPAPER_IO_AUTH_LOSS_OK abort=exactly-once order=service-before-revoke peer=identity-scoped");
    return 0;
}
