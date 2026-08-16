#include "wallpaper_controller.h"
#include "ui_metrics.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lv_lib_pm.h"
#include "wallpaper_app.h"
#include "wallpaper_view.h"

#define WALLPAPER_CATALOG_RETRY_DELAY_MS 20U
#define WALLPAPER_CATALOG_MAX_ATTEMPTS 3U
#define WALLPAPER_MODAL_SETTLEMENT_RETRY_DELAY_MS 20U
#define WALLPAPER_MODAL_SETTLEMENT_MAX_ATTEMPTS 3U
#define WALLPAPER_CAROUSEL_SLOTS 3U

typedef enum {
    WALLPAPER_MODAL_SETTLEMENT_NONE = 0,
    WALLPAPER_MODAL_SETTLEMENT_MOVE_CANCEL,
    WALLPAPER_MODAL_SETTLEMENT_DELETE_CLOSE,
} wallpaper_modal_settlement_kind_t;

static lv_obj_t *s_face;
#define s_runtime (*wallpaper_runtime_shared())
/* The runtime owns accepted business state, cache, preview player,
   and frame tokens for the active Wallpaper visit. */
static app_ui_wallpaper_state_t s_state;
static app_ui_msg_t s_deferred_state;
static uint32_t s_state_sequence;
static uint32_t s_presented_neighbor_id;
static uint32_t s_session_sequence_floor;
static int8_t s_presented_neighbor_direction;
static bool s_rendered;
static bool s_exit_dispatched;
static bool s_deferred_state_valid;
static bool s_session_active;
static bool s_state_seen;
static bool s_reentry_requires_newer;
static bool s_session_sequence_floor_valid;
static bool s_radio_requested;
static bool s_settings_obscured;
static lv_timer_t *s_catalog_retry_timer;
static uintptr_t s_catalog_retry_identity_counter;
static uintptr_t s_catalog_retry_identity;
static uint64_t s_catalog_retry_visit_token;
static uint64_t s_visit_token;
static uint8_t s_catalog_attempts;
static uint64_t s_owned_visit_token;
static lv_timer_t *s_modal_settlement_retry_timer;
static uintptr_t s_modal_settlement_retry_identity_counter;
static uintptr_t s_modal_settlement_retry_identity;
static uint64_t s_modal_settlement_retry_visit_token;
static wallpaper_modal_settlement_kind_t
    s_modal_settlement_retry_kind;
static uint8_t s_modal_settlement_attempts;
static bool s_modal_move_cancel_pending;
static bool s_modal_move_cancel_posted;
static uint32_t s_modal_move_cancel_item_id;
static uint32_t s_modal_move_cancel_started_sequence;
static bool s_modal_delete_close_pending;
static bool s_modal_delete_close_posted;
static uint32_t s_modal_delete_close_item_id;
static uint32_t s_modal_delete_close_started_sequence;
static bool s_modal_preemption_aborted;
static wallpaper_controller_modal_abort_cb_t
    s_modal_preemption_abort_callback;
static void *s_modal_preemption_abort_context;
static uint32_t s_stale_destroy_callbacks;
static bool s_visit_built;
static bool s_visit_active;
static bool s_visit_owned;
static bool s_destroy_callback_due;
static bool s_catalog_posted;
static bool s_catalog_unavailable;

static void render(void);
static void apply_state_message(const app_ui_msg_t *message);
static const app_ui_wallpaper_item_t *resolve_visible_index(
    uint16_t visible_index);
static void preview_stop(void);
static void catalog_retry_timer_cb(lv_timer_t *timer);
static void modal_settlement_retry_timer_cb(lv_timer_t *timer);
static void show_catalog_unavailable(void);
static void show_wallpaper_unavailable(lv_obj_t *face);
static void teardown_owned_visit(
    uint64_t visit_token, bool terminal_commands);
static bool post_command(
    app_ui_command_type_t type, uint32_t item_id);
static bool rebind_active_for(
    const app_ui_wallpaper_state_t *state);
static void reset_modal_preemption(bool notify_abort);
static void advance_modal_preemption(void);

static bool management_obscured(
    const app_ui_wallpaper_state_t *state)
{
    return s_settings_obscured || rebind_active_for(state);
}

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_item.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
}

bool wallpaper_controller_visit_active(void)
{
    return s_visit_owned && s_visit_active && s_visit_built &&
        s_owned_visit_token == s_visit_token &&
        s_runtime.initialized;
}

#if !defined(ESP_PLATFORM)
void wallpaper_controller_test_seed_visit_token(uint64_t token)
{
    s_visit_token = token;
}
#endif

static bool next_catalog_retry_identity(uintptr_t *identity)
{
    if (identity == NULL ||
        s_catalog_retry_identity_counter == UINTPTR_MAX) {
        return false;
    }
    ++s_catalog_retry_identity_counter;
    *identity = s_catalog_retry_identity_counter;
    return true;
}

static void cancel_catalog_retry(void)
{
    if (s_catalog_retry_timer != NULL) {
        lv_timer_t *const timer = s_catalog_retry_timer;
        s_catalog_retry_timer = NULL;
        s_catalog_retry_identity = 0U;
        s_catalog_retry_visit_token = 0U;
        lv_timer_del(timer);
    }
}

static bool post_catalog_for_visit(void)
{
    if (!wallpaper_controller_visit_active() || s_catalog_posted ||
        s_catalog_unavailable ||
        s_catalog_attempts >= WALLPAPER_CATALOG_MAX_ATTEMPTS ||
        s_catalog_retry_timer != NULL) {
        return false;
    }
    ++s_catalog_attempts;
    if (post_command(APP_UI_CMD_WALLPAPER_CATALOG_REQUEST, 0U)) {
        s_catalog_posted = true;
        cancel_catalog_retry();
        post_command(APP_UI_CMD_OPEN_APP, 0U);
        if (post_command(APP_UI_CMD_WALLPAPER_RADIO_START, 0U)) {
            s_radio_requested = true;
        }
        return true;
    }
    if (s_catalog_attempts == WALLPAPER_CATALOG_MAX_ATTEMPTS) {
        show_catalog_unavailable();
        return false;
    }
    uintptr_t retry_identity = 0U;
    if (!next_catalog_retry_identity(&retry_identity)) {
        show_catalog_unavailable();
        return false;
    }
    s_catalog_retry_identity = retry_identity;
    s_catalog_retry_visit_token = s_visit_token;
    s_catalog_retry_timer = lv_timer_create(
        catalog_retry_timer_cb, WALLPAPER_CATALOG_RETRY_DELAY_MS,
        (void *)retry_identity);
    if (s_catalog_retry_timer == NULL) {
        s_catalog_retry_identity = 0U;
        s_catalog_retry_visit_token = 0U;
        show_catalog_unavailable();
    }
    return false;
}

static void catalog_retry_timer_cb(lv_timer_t *timer)
{
    if (timer == NULL || timer != s_catalog_retry_timer) {
        return;
    }
    const uintptr_t retry_identity =
        (uintptr_t)lv_timer_get_user_data(timer);
    if (retry_identity == 0U ||
        retry_identity != s_catalog_retry_identity ||
        s_catalog_retry_visit_token != s_visit_token ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    s_catalog_retry_timer = NULL;
    s_catalog_retry_identity = 0U;
    s_catalog_retry_visit_token = 0U;
    lv_timer_del(timer);
    (void)post_catalog_for_visit();
}

static wallpaper_runtime_preview_snapshot_t preview_snapshot(void)
{
    wallpaper_runtime_preview_snapshot_t snapshot = {0};
    (void)wallpaper_runtime_preview_snapshot(&s_runtime, &snapshot);
    return snapshot;
}

static bool present_preview_frame(
    const lv_image_dsc_t *descriptor,
    uint8_t slot, uint32_t sequence, void *context)
{
    (void)context;
    return wallpaper_view_set_preview_frame(
        descriptor, slot, sequence);
}

static void preview_stop(void)
{
    wallpaper_runtime_preview_stop(&s_runtime);
}

static bool preview_request(uint32_t item_id, void *context)
{
    (void)context;
    const bool accepted = wallpaper_runtime_preview_request(
        &s_runtime, item_id, present_preview_frame, NULL);
    render();
    return accepted;
}

static void preview_close(void *context)
{
    (void)context;
    wallpaper_runtime_preview_stop(&s_runtime);
    render();
}

static const app_ui_wallpaper_slot_t *carousel_slot_at(
    const app_ui_wallpaper_state_t *state, uint8_t index)
{
    if (state == NULL) {
        return NULL;
    }
    if (index == 0U) {
        return &state->carousel.previous;
    }
    if (index == 1U) {
        return &state->carousel.current;
    }
    return index == 2U ? &state->carousel.next : NULL;
}

static const app_ui_wallpaper_item_t *resolve_visible_index_from(
    const app_ui_wallpaper_state_t *state,
    uint16_t visible_index)
{
    for (uint8_t index = 0U; index < WALLPAPER_CAROUSEL_SLOTS;
         ++index) {
        const app_ui_wallpaper_slot_t *slot =
            carousel_slot_at(state, index);
        if (slot != NULL && slot->valid != 0U &&
            slot->visible_index == visible_index &&
            slot->item.available != 0U) {
            return &slot->item;
        }
    }
    return NULL;
}

static const app_ui_wallpaper_item_t *resolve_visible_index(
    uint16_t visible_index)
{
    return resolve_visible_index_from(&s_state, visible_index);
}

static const wallpaper_runtime_cache_snapshot_t *snapshot_cache_find(
    const wallpaper_runtime_snapshot_t *snapshot, uint32_t item_id)
{
    if (snapshot == NULL || item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        if (snapshot->cache[index].item_id == item_id) {
            return &snapshot->cache[index];
        }
    }
    return NULL;
}

static uint32_t effective_selected_item_id(void)
{
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (wallpaper_runtime_snapshot(&s_runtime, &snapshot) &&
        snapshot.display_item_id != 0U) {
        return snapshot.display_item_id;
    }
    return s_state.carousel.selected_item_id;
}

static void clear_presented_neighbor(void)
{
    s_presented_neighbor_id = 0U;
    s_presented_neighbor_direction = 0;
}

static uint8_t transfer_percent(
    const app_ui_wallpaper_state_t *state)
{
    if (state->transfer_total_bytes == 0U) {
        return 0U;
    }
    if (state->transfer_received_bytes >=
        state->transfer_total_bytes) {
        return 100U;
    }
    return (uint8_t)(
        ((uint64_t)state->transfer_received_bytes * 100U) /
        state->transfer_total_bytes);
}

static const char *error_text(uint16_t error_code)
{
    switch (error_code) {
        case APP_UI_WALLPAPER_ERROR_UNSUPPORTED_VERSION:
            return "Update EEPaki";
        case APP_UI_WALLPAPER_ERROR_NOT_OWNER:
            return "Owned by another phone";
        case APP_UI_WALLPAPER_ERROR_AUTH_REQUIRED:
            return "Pairing required";
        case APP_UI_WALLPAPER_ERROR_BUSY:
            return "Transfer busy";
        case APP_UI_WALLPAPER_ERROR_INVALID_FORMAT:
            return "Invalid image";
        case APP_UI_WALLPAPER_ERROR_INVALID_LENGTH:
            return "Invalid size";
        case APP_UI_WALLPAPER_ERROR_INVALID_OFFSET:
            return "Transfer out of order";
        case APP_UI_WALLPAPER_ERROR_CHUNK_CRC_MISMATCH:
            return "Chunk check failed";
        case APP_UI_WALLPAPER_ERROR_IMAGE_SHA_MISMATCH:
            return "Image check failed";
        case APP_UI_WALLPAPER_ERROR_FLASH_FULL:
            return "Storage full";
        case APP_UI_WALLPAPER_ERROR_FLASH_IO:
            return "Storage unavailable";
        case APP_UI_WALLPAPER_ERROR_TIMEOUT:
            return "Transfer timed out";
        case APP_UI_WALLPAPER_ERROR_TRANSFER_NOT_FOUND:
            return "Transfer not found";
        case APP_UI_WALLPAPER_ERROR_DELETE_FAILED:
            return "Delete failed";
        case APP_UI_WALLPAPER_ERROR_INTERNAL:
            return "Wallpaper unavailable";
        default:
            return "Try again";
    }
}

static bool six_digit_passkey(const char *passkey)
{
    if (passkey == NULL) {
        return false;
    }
    for (size_t index = 0U; index < 6U; ++index) {
        if (passkey[index] < '0' || passkey[index] > '9') {
            return false;
        }
    }
    return passkey[6] == '\0';
}

static bool rebind_active_for(
    const app_ui_wallpaper_state_t *state)
{
    return state != NULL &&
           (state->rebind_state == APP_UI_WALLPAPER_REBIND_ARMED ||
            state->rebind_state == APP_UI_WALLPAPER_REBIND_PAIRING) &&
           state->rebind_seconds_remaining >= 1U &&
           state->rebind_seconds_remaining <= 30U &&
           six_digit_passkey(state->passkey_text);
}

static void format_status(
    wallpaper_view_render_data_t *data,
    const wallpaper_runtime_snapshot_t *runtime_snapshot)
{
    const char *status = "";
    const char *detail = "";
    data->transfer_percent = transfer_percent(&s_state);
    data->transfer_visible = false;
    data->status_visible = false;
    if (runtime_snapshot->cache_warming) {
        status = "Loading wallpapers";
        detail = "Preparing images";
        data->status_visible = true;
    } else if (preview_snapshot().failure ||
               s_state.error_code ==
                   APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE) {
        status = "Error";
        detail = "Animation unavailable";
        data->status_visible = true;
    } else if (
        !data->empty &&
        (runtime_snapshot->local_image_error ||
         (s_state.carousel.total_count > 0U &&
          data->current_image == NULL))) {
        status = "Error";
        detail = "Wallpaper unavailable";
        data->status_visible = true;
    } else if (s_state.ble_lifecycle ==
        APP_UI_WALLPAPER_BLE_STARTING) {
        status = "Starting";
        detail = "Preparing Bluetooth";
        data->status_visible = true;
    } else if (s_state.ble_lifecycle ==
               APP_UI_WALLPAPER_BLE_STOPPING) {
        status = "Stopping";
        detail = "Closing Bluetooth";
        data->status_visible = true;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING) {
        status = "Transferring";
        data->status_visible = true;
        data->transfer_visible = true;
        (void)snprintf(
            data->detail, sizeof(data->detail),
            "Transfer %u%%", data->transfer_percent);
        detail = data->detail;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_ERROR) {
        status = "Error";
        detail = error_text(s_state.error_code);
        data->status_visible = true;
    }
    (void)snprintf(
        data->status, sizeof(data->status), "%s", status);
    if (detail != data->detail) {
        (void)snprintf(
            data->detail, sizeof(data->detail), "%s", detail);
    }
}

static bool delete_blocked(void)
{
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    return state->delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING ||
           state->carousel.total_count == 0U ||
           state->carousel.selected_item_id == 0U;
}

static bool delete_blocked_for(
    const app_ui_wallpaper_state_t *state)
{
    return state == NULL ||
           state->delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING ||
           state->carousel.total_count == 0U ||
           state->carousel.selected_item_id == 0U;
}

static bool state_sequence_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) > 0;
}

static bool state_sequence_at_or_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) >= 0;
}

static bool next_modal_settlement_retry_identity(
    uintptr_t *identity)
{
    if (identity == NULL ||
        s_modal_settlement_retry_identity_counter == UINTPTR_MAX) {
        return false;
    }
    ++s_modal_settlement_retry_identity_counter;
    *identity = s_modal_settlement_retry_identity_counter;
    return true;
}

static void cancel_modal_settlement_retry(void)
{
    if (s_modal_settlement_retry_timer != NULL) {
        lv_timer_t *const timer = s_modal_settlement_retry_timer;
        s_modal_settlement_retry_timer = NULL;
        lv_timer_del(timer);
    }
    s_modal_settlement_retry_identity = 0U;
    s_modal_settlement_retry_visit_token = 0U;
}

static void clear_modal_move_runtime_transaction(void)
{
    if (!s_runtime.initialized) {
        return;
    }
    s_runtime.pending_item_id = 0U;
    s_runtime.cancel_item_id = 0U;
    s_runtime.cancel_started_sequence = 0U;
    s_runtime.pending_direction = 0;
    s_runtime.pending_started_ms = 0U;
    s_runtime.transaction_phase = WALLPAPER_TRANSACTION_IDLE;
    s_runtime.management_visual_committed = false;
}

static void reset_modal_preemption(bool notify_abort)
{
    const bool pending = s_modal_move_cancel_pending ||
        s_modal_delete_close_pending ||
        s_modal_settlement_retry_timer != NULL;
    cancel_modal_settlement_retry();
    if (s_modal_move_cancel_pending) {
        clear_modal_move_runtime_transaction();
    }
    s_modal_settlement_retry_kind =
        WALLPAPER_MODAL_SETTLEMENT_NONE;
    s_modal_settlement_attempts = 0U;
    s_modal_move_cancel_pending = false;
    s_modal_move_cancel_posted = false;
    s_modal_move_cancel_item_id = 0U;
    s_modal_move_cancel_started_sequence = 0U;
    s_modal_delete_close_pending = false;
    s_modal_delete_close_posted = false;
    s_modal_delete_close_item_id = 0U;
    s_modal_delete_close_started_sequence = 0U;
    s_modal_preemption_aborted = notify_abort && pending;
    if (s_modal_preemption_aborted &&
        s_modal_preemption_abort_callback != NULL) {
        wallpaper_controller_modal_abort_cb_t const callback =
            s_modal_preemption_abort_callback;
        void *const context = s_modal_preemption_abort_context;
        callback(context);
    }
}

static void abort_modal_preemption(void)
{
    reset_modal_preemption(true);
    if (wallpaper_controller_visit_active()) {
        render();
    }
}

static void clear_modal_move_barrier(void)
{
    s_modal_move_cancel_pending = false;
    s_modal_move_cancel_posted = false;
    s_modal_move_cancel_item_id = 0U;
    s_modal_move_cancel_started_sequence = 0U;
}

static void wait_for_authoritative_modal_move_idle(void)
{
    s_modal_move_cancel_posted = true;
    s_modal_move_cancel_started_sequence =
        s_runtime.state_sequence;
    s_modal_settlement_retry_kind =
        WALLPAPER_MODAL_SETTLEMENT_NONE;
    s_modal_settlement_attempts = 0U;
}

static bool settle_modal_move_without_cancel(
    bool require_newer_idle)
{
    switch (s_runtime.transaction_phase) {
        case WALLPAPER_TRANSACTION_MOVE_PENDING:
        case WALLPAPER_TRANSACTION_ACKNOWLEDGED:
            return false;
        case WALLPAPER_TRANSACTION_SELECT_POSTED:
        case WALLPAPER_TRANSACTION_CANCEL_PENDING:
        case WALLPAPER_TRANSACTION_CANCEL_POSTED:
            cancel_modal_settlement_retry();
            wait_for_authoritative_modal_move_idle();
            return true;
        case WALLPAPER_TRANSACTION_IDLE:
            if (require_newer_idle &&
                !state_sequence_after(
                    s_runtime.state_sequence,
                    s_modal_move_cancel_started_sequence)) {
                return true;
            }
            cancel_modal_settlement_retry();
            clear_modal_move_barrier();
            s_modal_settlement_retry_kind =
                WALLPAPER_MODAL_SETTLEMENT_NONE;
            s_modal_settlement_attempts = 0U;
            advance_modal_preemption();
            return true;
        default:
            return true;
    }
}

static wallpaper_modal_settlement_kind_t
pending_modal_settlement_kind(void)
{
    if (s_modal_move_cancel_pending &&
        !s_modal_move_cancel_posted) {
        return WALLPAPER_MODAL_SETTLEMENT_MOVE_CANCEL;
    }
    if (s_modal_delete_close_pending &&
        !s_modal_delete_close_posted) {
        return WALLPAPER_MODAL_SETTLEMENT_DELETE_CLOSE;
    }
    return WALLPAPER_MODAL_SETTLEMENT_NONE;
}

static bool schedule_modal_settlement_retry(
    wallpaper_modal_settlement_kind_t kind)
{
    uintptr_t retry_identity = 0U;
    if (!next_modal_settlement_retry_identity(&retry_identity)) {
        abort_modal_preemption();
        return false;
    }
    s_modal_settlement_retry_identity = retry_identity;
    s_modal_settlement_retry_visit_token = s_visit_token;
    s_modal_settlement_retry_kind = kind;
    s_modal_settlement_retry_timer = lv_timer_create(
        modal_settlement_retry_timer_cb,
        WALLPAPER_MODAL_SETTLEMENT_RETRY_DELAY_MS,
        (void *)retry_identity);
    if (s_modal_settlement_retry_timer == NULL) {
        s_modal_settlement_retry_identity = 0U;
        s_modal_settlement_retry_visit_token = 0U;
        abort_modal_preemption();
        return false;
    }
    return true;
}

static bool post_modal_move_cancel(void)
{
    const wallpaper_transaction_phase_t previous_phase =
        s_runtime.transaction_phase;
    const uint32_t previous_pending_item_id =
        s_runtime.pending_item_id;
    const uint32_t previous_cancel_item_id =
        s_runtime.cancel_item_id;
    const uint32_t previous_cancel_started_sequence =
        s_runtime.cancel_started_sequence;
    const int8_t previous_pending_direction =
        s_runtime.pending_direction;
    const uint64_t previous_pending_started_ms =
        s_runtime.pending_started_ms;
    const bool previous_management_visual_committed =
        s_runtime.management_visual_committed;
    if (wallpaper_runtime_transition(
            &s_runtime, s_modal_move_cancel_item_id, false)) {
        s_modal_move_cancel_posted = true;
        s_modal_move_cancel_started_sequence =
            s_runtime.state_sequence;
        return true;
    }
    s_runtime.transaction_phase = previous_phase;
    s_runtime.pending_item_id = previous_pending_item_id;
    s_runtime.cancel_item_id = previous_cancel_item_id;
    s_runtime.cancel_started_sequence =
        previous_cancel_started_sequence;
    s_runtime.pending_direction = previous_pending_direction;
    s_runtime.pending_started_ms = previous_pending_started_ms;
    s_runtime.management_visual_committed =
        previous_management_visual_committed;
    return false;
}

static bool post_modal_delete_close(void)
{
    if (!post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            s_modal_delete_close_item_id)) {
        return false;
    }
    s_modal_delete_close_posted = true;
    s_modal_delete_close_started_sequence =
        s_runtime.state_sequence;
    return true;
}

static void advance_modal_preemption(void)
{
    if (s_modal_preemption_aborted ||
        s_modal_settlement_retry_timer != NULL ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    const wallpaper_modal_settlement_kind_t kind =
        pending_modal_settlement_kind();
    if (kind == WALLPAPER_MODAL_SETTLEMENT_NONE) {
        s_modal_settlement_retry_kind = kind;
        s_modal_settlement_attempts = 0U;
        return;
    }
    if (s_modal_settlement_retry_kind != kind) {
        s_modal_settlement_retry_kind = kind;
        s_modal_settlement_attempts = 0U;
    }
    if (kind == WALLPAPER_MODAL_SETTLEMENT_MOVE_CANCEL &&
        settle_modal_move_without_cancel(false)) {
        return;
    }
    ++s_modal_settlement_attempts;
    const bool posted =
        kind == WALLPAPER_MODAL_SETTLEMENT_MOVE_CANCEL
            ? post_modal_move_cancel()
            : post_modal_delete_close();
    if (posted) {
        s_modal_settlement_retry_kind =
            WALLPAPER_MODAL_SETTLEMENT_NONE;
        s_modal_settlement_attempts = 0U;
        return;
    }
    if (s_modal_settlement_attempts >=
        WALLPAPER_MODAL_SETTLEMENT_MAX_ATTEMPTS) {
        abort_modal_preemption();
        return;
    }
    (void)schedule_modal_settlement_retry(kind);
}

static void modal_settlement_retry_timer_cb(lv_timer_t *timer)
{
    if (timer == NULL || timer != s_modal_settlement_retry_timer) {
        return;
    }
    const uintptr_t retry_identity =
        (uintptr_t)lv_timer_get_user_data(timer);
    if (retry_identity == 0U ||
        retry_identity != s_modal_settlement_retry_identity ||
        s_modal_settlement_retry_visit_token != s_visit_token ||
        s_modal_settlement_retry_kind ==
            WALLPAPER_MODAL_SETTLEMENT_NONE ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    s_modal_settlement_retry_timer = NULL;
    s_modal_settlement_retry_identity = 0U;
    s_modal_settlement_retry_visit_token = 0U;
    lv_timer_del(timer);
    advance_modal_preemption();
}

static void deactivate_session(void)
{
    bool floor_valid = s_state_seen;
    uint32_t floor = s_state_sequence;
    if (s_deferred_state_valid &&
        (!floor_valid ||
         state_sequence_at_or_after(
             s_deferred_state.sequence, floor))) {
        floor = s_deferred_state.sequence;
        floor_valid = true;
    }
    s_session_active = false;
    s_session_sequence_floor = floor;
    s_session_sequence_floor_valid = floor_valid;
    s_reentry_requires_newer = floor_valid;
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
}

static void apply_interaction_semantic_ack(
    const app_ui_msg_t *message)
{
    wallpaper_runtime_snapshot_t snapshot = {0};
    (void)wallpaper_runtime_snapshot(&s_runtime, &snapshot);
    const app_ui_wallpaper_state_t *state =
        &message->payload.wallpaper;
    wallpaper_view_semantic_ack_t ack = {
        .state_sequence = message->sequence,
        .neighbor_direction = state->carousel.transition_direction,
        .delete_state = state->delete_state,
        .delete_blocked = delete_blocked_for(state),
        .transition_active =
            state->carousel.transition_active != 0U,
    };
    ack.target_selected =
        !ack.transition_active && s_presented_neighbor_id != 0U &&
        s_runtime.transaction_phase ==
            WALLPAPER_TRANSACTION_SELECT_POSTED &&
        s_runtime.pending_item_id == s_presented_neighbor_id &&
        state->carousel.selected_item_id == s_presented_neighbor_id &&
        state->carousel.current.item.item_id == s_presented_neighbor_id;
    if (ack.transition_active) {
        const app_ui_wallpaper_item_t *target =
            resolve_visible_index_from(
                state,
                state->carousel.transition_target_visible_index);
        const wallpaper_runtime_cache_snapshot_t *entry =
            target != NULL
                ? snapshot_cache_find(&snapshot, target->item_id)
                : NULL;
        const bool presented_matches =
            target != NULL &&
            s_presented_neighbor_id == target->item_id &&
            s_presented_neighbor_direction ==
                state->carousel.transition_direction;
        if (entry != NULL &&
            entry->state == WALLPAPER_CACHE_READY &&
            entry->descriptor != NULL) {
            if (!presented_matches) {
                s_presented_neighbor_id = entry->item_id;
                s_presented_neighbor_direction =
                    state->carousel.transition_direction;
            }
            ack.neighbor_image = entry->descriptor;
            ack.neighbor_item_id = entry->item_id;
        } else {
            ack.neighbor_failed = true;
            clear_presented_neighbor();
        }
    } else if (s_presented_neighbor_id != 0U) {
        const wallpaper_runtime_cache_snapshot_t *presented =
            snapshot_cache_find(&snapshot, s_presented_neighbor_id);
        if (presented != NULL &&
            presented->state == WALLPAPER_CACHE_READY &&
            presented->descriptor != NULL) {
            ack.neighbor_image = presented->descriptor;
            ack.neighbor_item_id = presented->item_id;
            ack.neighbor_direction =
                s_presented_neighbor_direction;
        } else {
            ack.neighbor_failed = true;
            clear_presented_neighbor();
        }
    }
    wallpaper_view_apply_semantic_ack(&ack);
}

static bool swipe_begin(
    int8_t direction, wallpaper_view_neighbor_t *neighbor,
    void *context)
{
    (void)context;
    if (neighbor == NULL) {
        return false;
    }
    memset(neighbor, 0, sizeof(*neighbor));
    clear_presented_neighbor();
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (!wallpaper_runtime_snapshot(&s_runtime, &snapshot)) {
        return false;
    }
    const app_ui_wallpaper_state_t *authoritative = &snapshot.state;
    if (snapshot.cache_warming ||
        authoritative->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING ||
        (authoritative->carousel.transition_active != 0U &&
         authoritative->carousel.transition_direction == direction)) {
        return false;
    }
    if (s_state.delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING) {
        return false;
    }
    if (s_state.delete_state !=
        APP_UI_WALLPAPER_DELETE_CLOSED) {
        (void)post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            effective_selected_item_id());
    }
    wallpaper_runtime_neighbor_t runtime_neighbor = {0};
    if (!wallpaper_runtime_move(
            &s_runtime, direction, &runtime_neighbor)) {
        clear_presented_neighbor();
        return false;
    }
    s_presented_neighbor_id = runtime_neighbor.item_id;
    s_presented_neighbor_direction = direction;
    *neighbor = (wallpaper_view_neighbor_t){
        .image = runtime_neighbor.descriptor,
        .item_id = runtime_neighbor.item_id,
        .direction = runtime_neighbor.direction,
    };
    return true;
}

static void transition_complete(
    uint32_t item_id, void *context)
{
    (void)context;
    (void)wallpaper_runtime_transition(
        &s_runtime, item_id, true);
}

static void transition_cancel(
    uint32_t item_id, void *context)
{
    (void)context;
    if (item_id != 0U) {
        (void)wallpaper_runtime_transition(
            &s_runtime, item_id, false);
    }
}

static bool delete_reveal(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    if (!delete_blocked() &&
        state->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL,
            effective_selected_item_id());
    }
    return false;
}

static void delete_tap(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    if (delete_blocked()) {
        return;
    }
    if (state->delete_state ==
        APP_UI_WALLPAPER_DELETE_REVEALED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE_ARM,
            effective_selected_item_id());
    } else if (
        state->delete_state ==
        APP_UI_WALLPAPER_DELETE_ARMED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE,
            effective_selected_item_id());
    }
}

static bool delete_close(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    const uint32_t item_id = effective_selected_item_id();
    if (state->delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING &&
        item_id != 0U) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            item_id);
    }
    return false;
}

static void hold_begin(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_BEGIN, 0U);
}

static void hold_release(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_RELEASE, 0U);
}

static void hold_cancel(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
}

static void interaction_complete(void *context)
{
    (void)context;
    if (!s_deferred_state_valid) {
        return;
    }
    app_ui_msg_t deferred = s_deferred_state;
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    apply_state_message(&deferred);
}

static const wallpaper_view_callbacks_t s_callbacks = {
    .swipe_begin = swipe_begin,
    .transition_complete = transition_complete,
    .transition_cancel = transition_cancel,
    .delete_reveal = delete_reveal,
    .delete_tap = delete_tap,
    .delete_close = delete_close,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
    .preview_request = preview_request,
    .preview_close = preview_close,
    .interaction_complete = interaction_complete,
};

static void clean_view(void)
{
    wallpaper_surface_t *surface = wallpaper_view_surface();
    if (surface != NULL && s_runtime.surface == surface) {
        wallpaper_runtime_set_obscured(&s_runtime, true);
        wallpaper_runtime_detach(&s_runtime);
    }
    wallpaper_view_stop();
    if (s_face != NULL && lv_obj_is_valid(s_face)) {
        lv_obj_clean(s_face);
    }
}

static void show_wallpaper_unavailable(lv_obj_t *face)
{
    if (face == NULL || !lv_obj_is_valid(face)) {
        return;
    }
    lv_obj_clean(face);
    lv_obj_t *const label = lv_label_create(face);
    if (label != NULL) {
        lv_label_set_text(label, "Wallpaper unavailable");
        lv_obj_center(label);
    }
}

static void show_catalog_unavailable(void)
{
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_catalog_unavailable = true;
    render();
}

static void render(void)
{
    if (s_face == NULL) {
        return;
    }
    wallpaper_runtime_snapshot_t runtime_snapshot = {0};
    if (!wallpaper_runtime_snapshot(&s_runtime, &runtime_snapshot)) {
        return;
    }
    const wallpaper_runtime_cache_snapshot_t *current_metadata =
        snapshot_cache_find(
            &runtime_snapshot, runtime_snapshot.display_item_id);
    const lv_image_dsc_t *current =
        runtime_snapshot.display_descriptor;
    const uint16_t focused_index =
        runtime_snapshot.display_visible_index;
    const wallpaper_runtime_cache_snapshot_t *neighbor = NULL;
    bool neighbor_failed = false;
    clear_presented_neighbor();
    if (s_state.carousel.transition_active != 0U) {
        const app_ui_wallpaper_item_t *target =
            resolve_visible_index(
                s_state.carousel.transition_target_visible_index);
        if (target != NULL) {
            const wallpaper_runtime_cache_snapshot_t *target_entry =
                snapshot_cache_find(&runtime_snapshot, target->item_id);
            if (target_entry != NULL &&
                target_entry->state == WALLPAPER_CACHE_READY) {
                neighbor = target_entry;
                s_presented_neighbor_id = target_entry->item_id;
                s_presented_neighbor_direction =
                    s_state.carousel.transition_direction;
            } else if (
                target_entry != NULL &&
                target_entry->state ==
                    WALLPAPER_CACHE_FAILED) {
                neighbor_failed = true;
            }
        }
    }
    wallpaper_view_render_data_t data = {
        .current_image =
            current,
        .neighbor_image =
            neighbor != NULL ? neighbor->descriptor : NULL,
        .current_item_id =
            current != NULL ? runtime_snapshot.display_item_id : 0U,
        .neighbor_item_id = s_presented_neighbor_id,
        .state_sequence = s_state_sequence,
        .focused_index = focused_index,
        .total_count = s_state.carousel.total_count,
        .neighbor_direction = s_presented_neighbor_direction,
        .delete_state = s_state.delete_state,
        .empty =
            s_state.carousel.total_count == 0U ||
            (!runtime_snapshot.cache_warming &&
             runtime_snapshot.all_visible_failed),
        .delete_blocked = delete_blocked(),
        .transition_active =
            s_state.carousel.transition_active != 0U,
        .neighbor_failed = neighbor_failed,
        .cache_loading = runtime_snapshot.cache_warming,
        .mode = preview_snapshot().active
                    ? WALLPAPER_VIEW_MODE_PREVIEW
                    : WALLPAPER_VIEW_MODE_GALLERY,
    };
    data.input_enabled =
        !runtime_snapshot.cache_warming &&
        (s_state.carousel.total_count == 0U || current != NULL);
    (void)snprintf(
        data.title, sizeof(data.title), "%s",
        current_metadata == NULL ||
                current_metadata->name[0] == '\0'
            ? "Wallpaper"
            : current_metadata->name);
    format_status(&data, &runtime_snapshot);
    if (s_catalog_unavailable) {
        data.empty = true;
        data.input_enabled = false;
        data.status_visible = true;
        (void)snprintf(
            data.status, sizeof(data.status), "Catalog unavailable");
        data.detail[0] = '\0';
    }
    s_rendered = wallpaper_view_render_carousel(
        s_face, &data, &s_callbacks);
    wallpaper_surface_t *surface = wallpaper_view_surface();
    if (s_rendered &&
        (surface == NULL || s_runtime.surface != surface)) {
        s_rendered = false;
    }
    if (!s_rendered) {
        clean_view();
    }
    wallpaper_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
}

static void runtime_cache_changed(void *context)
{
    (void)context;
    if (!wallpaper_view_interaction_active()) {
        render();
    }
}

static void teardown_owned_visit(
    uint64_t visit_token, bool terminal_commands)
{
    if (!s_visit_owned || visit_token == 0U ||
        visit_token != s_owned_visit_token) {
        return;
    }
    reset_modal_preemption(true);
    s_visit_owned = false;
    s_visit_active = false;
    s_visit_built = false;
    cancel_catalog_retry();
    wallpaper_runtime_set_cache_observer(&s_runtime, NULL, NULL);
    deactivate_session();
    if (terminal_commands) {
        (void)post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    }
    preview_stop();
    wallpaper_runtime_set_obscured(&s_runtime, true);
    wallpaper_runtime_detach(&s_runtime);
    if (terminal_commands && s_radio_requested) {
        (void)post_command(APP_UI_CMD_WALLPAPER_RADIO_STOP, 0U);
    }
    s_radio_requested = false;
    if (terminal_commands) {
        (void)post_command(APP_UI_CMD_CLOSE_APP, 0U);
    }
    clean_view();
    s_settings_obscured = false;
    wallpaper_runtime_deinit(&s_runtime);
    s_face = NULL;
    s_rendered = false;
    s_catalog_unavailable = false;
    s_owned_visit_token = 0U;
}

void wallpaper_controller_build(lv_obj_t *screen)
{
    if (screen == NULL) {
        return;
    }
    if (s_destroy_callback_due) {
        teardown_owned_visit(s_owned_visit_token, false);
        ++s_stale_destroy_callbacks;
        s_destroy_callback_due = false;
    }
    s_visit_token = s_visit_token + 1U;
    if (s_visit_token == 0U) {
        s_visit_token = 1U;
    }
    s_owned_visit_token = s_visit_token;
    s_visit_owned = true;
    s_destroy_callback_due = true;
    s_visit_built = false;
    s_visit_active = false;
    s_catalog_attempts = 0U;
    s_catalog_posted = false;
    s_catalog_unavailable = false;
    s_radio_requested = false;
    s_rendered = false;
    s_exit_dispatched = false;
    s_session_active = false;
    s_reentry_requires_newer = false;
    s_session_sequence_floor_valid = false;
    s_session_sequence_floor = 0U;
    s_state_sequence = 0U;
    s_state_seen = false;
    reset_modal_preemption(false);
    memset(&s_state, 0, sizeof(s_state));
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    s_deferred_state_valid = false;

    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_face = lv_obj_create(screen);
    if (s_face == NULL) {
        return;
    }
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_face, safe_size, safe_size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, 0, 0);
    lv_obj_set_style_clip_corner(s_face, false, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x0A1020), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);

    wallpaper_view_render_data_t initial = {
        .empty = true,
        .input_enabled = false,
        .mode = WALLPAPER_VIEW_MODE_GALLERY,
    };
    (void)snprintf(initial.title, sizeof(initial.title), "Wallpaper");
    if (!wallpaper_view_render_carousel(
            s_face, &initial, &s_callbacks)) {
        show_wallpaper_unavailable(s_face);
        return;
    }
    if (!wallpaper_runtime_init(&s_runtime, NULL) ||
        !wallpaper_runtime_attach(
            &s_runtime, wallpaper_view_surface())) {
        wallpaper_view_stop();
        show_wallpaper_unavailable(s_face);
        return;
    }
    s_rendered = true;
    s_visit_built = true;
}

void wallpaper_controller_destroy(void)
{
    if (s_stale_destroy_callbacks > 0U) {
        --s_stale_destroy_callbacks;
        return;
    }
    if (!s_destroy_callback_due) {
        return;
    }
    s_destroy_callback_due = false;
    teardown_owned_visit(s_owned_visit_token, false);
}

void wallpaper_controller_enter(void)
{
    reset_modal_preemption(false);
    s_visit_active = s_visit_owned && s_visit_built &&
        s_owned_visit_token == s_visit_token;
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_session_active = true;
    s_reentry_requires_newer = false;
    s_session_sequence_floor_valid = false;
    wallpaper_runtime_set_cache_observer(
        &s_runtime, runtime_cache_changed, NULL);
    wallpaper_runtime_set_obscured(
        &s_runtime, management_obscured(&s_state));
    (void)post_catalog_for_visit();
}

void wallpaper_controller_set_settings_obscured(bool obscured)
{
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_settings_obscured = obscured;
    wallpaper_runtime_set_obscured(
        &s_runtime, obscured || rebind_active_for(&s_state));
    if (!obscured) {
        render();
    }
}

static bool modal_business_idle(void)
{
    return s_runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE &&
           !s_modal_move_cancel_pending &&
           !s_modal_delete_close_pending &&
           !s_modal_preemption_aborted &&
           s_state.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED;
}

bool wallpaper_controller_prepare_modal_preemption(void)
{
    if (!wallpaper_controller_visit_active()) {
        return true;
    }

    const bool local_delete = wallpaper_view_delete_revealed();
    const bool business_delete =
        wallpaper_view_delete_reveal_pending();
    const uint32_t cancel_item_id = effective_selected_item_id();
    const wallpaper_transaction_phase_t phase =
        s_runtime.transaction_phase;
    if (s_modal_preemption_aborted) {
        return false;
    }
    if (!s_modal_move_cancel_pending &&
        (phase == WALLPAPER_TRANSACTION_MOVE_PENDING ||
         phase == WALLPAPER_TRANSACTION_ACKNOWLEDGED) &&
        cancel_item_id != 0U) {
        s_modal_move_cancel_pending = true;
        s_modal_move_cancel_posted = false;
        s_modal_move_cancel_item_id = cancel_item_id;
        s_modal_move_cancel_started_sequence = s_runtime.state_sequence;
    }
    if (!s_modal_delete_close_pending &&
        (local_delete || business_delete ||
         (s_state.delete_state != APP_UI_WALLPAPER_DELETE_CLOSED &&
          s_state.delete_state != APP_UI_WALLPAPER_DELETE_PENDING))) {
        s_modal_delete_close_pending = true;
        s_modal_delete_close_posted = false;
        s_modal_delete_close_item_id = cancel_item_id;
        s_modal_delete_close_started_sequence =
            s_runtime.state_sequence;
    }
    wallpaper_view_cancel_input();
    advance_modal_preemption();

    return modal_business_idle() &&
           !wallpaper_view_interaction_active() &&
           !wallpaper_view_delete_revealed();
}

void wallpaper_controller_set_modal_preemption_abort_callback(
    wallpaper_controller_modal_abort_cb_t callback, void *context)
{
    s_modal_preemption_abort_callback = callback;
    s_modal_preemption_abort_context = context;
    if (callback != NULL && s_modal_preemption_aborted) {
        callback(context);
    }
}

void wallpaper_controller_leave(void)
{
    const uint64_t visit_token = s_owned_visit_token;
    teardown_owned_visit(visit_token, true);
}

static void apply_state_message(const app_ui_msg_t *message)
{
    if (!wallpaper_app_state_valid(message)) {
        return;
    }
    const app_ui_wallpaper_state_t incoming =
        message->payload.wallpaper;
    if (!rebind_active_for(&incoming)) {
        if (s_modal_move_cancel_pending ||
            s_modal_delete_close_pending ||
            s_modal_settlement_retry_timer != NULL) {
            reset_modal_preemption(false);
        } else {
            s_modal_preemption_aborted = false;
        }
    }
    app_ui_wallpaper_state_t comparable_current = s_state;
    wallpaper_runtime_state(&s_runtime, message);
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (!wallpaper_runtime_snapshot(&s_runtime, &snapshot) ||
        snapshot.state_sequence != message->sequence) {
        return;
    }
    if (s_modal_move_cancel_pending &&
        !s_modal_move_cancel_posted &&
        s_modal_settlement_retry_timer != NULL &&
        s_modal_settlement_retry_kind ==
            WALLPAPER_MODAL_SETTLEMENT_MOVE_CANCEL) {
        (void)settle_modal_move_without_cancel(true);
    }
    if (s_modal_move_cancel_pending &&
        s_modal_move_cancel_posted &&
        state_sequence_after(
            message->sequence,
            s_modal_move_cancel_started_sequence) &&
        s_runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE) {
        clear_modal_move_barrier();
    }
    if (s_modal_delete_close_pending &&
        s_modal_delete_close_posted &&
        state_sequence_after(
            message->sequence,
            s_modal_delete_close_started_sequence) &&
        message->payload.wallpaper.delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
        s_modal_delete_close_pending = false;
        s_modal_delete_close_posted = false;
        s_modal_delete_close_item_id = 0U;
        s_modal_delete_close_started_sequence = 0U;
    }
    wallpaper_runtime_set_obscured(
        &s_runtime, management_obscured(&snapshot.state));
    if (incoming.exit_requested != 0U || incoming.page == 0U) {
        s_state = snapshot.state;
        s_state_sequence = snapshot.state_sequence;
        s_state_seen = true;
        const esp_err_t pop_result = s_exit_dispatched
            ? ESP_ERR_INVALID_STATE
            : lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT);
        const bool navigated = pop_result == ESP_OK ||
            (pop_result == ESP_ERR_NOT_FOUND &&
             lv_lib_pm_goto_root_ex(
                 "launcher", LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
        if (!s_exit_dispatched && navigated) {
            wallpaper_runtime_set_cache_observer(
                &s_runtime, NULL, NULL);
            preview_stop();
            wallpaper_runtime_detach(&s_runtime);
            clean_view();
            s_rendered = false;
            s_exit_dispatched = true;
            deactivate_session();
        }
        return;
    }
    const bool sequence_changed =
        snapshot.state_sequence != s_state_sequence;
    s_state = snapshot.state;
    s_state_sequence = snapshot.state_sequence;
    s_state_seen = true;
    s_exit_dispatched = false;
    app_ui_wallpaper_state_t comparable_next = s_state;
    comparable_next.hold_active = 0U;
    comparable_next.hold_percent = 0U;
    comparable_current.hold_active = 0U;
    comparable_current.hold_percent = 0U;
    const bool content_changed = !s_rendered ||
        memcmp(
            &comparable_next, &comparable_current,
            sizeof(comparable_next)) != 0;

    if (rebind_active_for(&s_state) && preview_snapshot().active) {
        preview_stop();
    }
    if (content_changed || sequence_changed) {
        render();
    } else {
        wallpaper_view_set_hold_progress(
            s_state.hold_active != 0U,
            s_state.hold_percent);
    }
}

void wallpaper_controller_state(const app_ui_msg_t *message)
{
    if (!wallpaper_controller_visit_active() ||
        s_catalog_unavailable ||
        !wallpaper_app_state_valid(message)) {
        return;
    }
    if (!s_session_active) {
        return;
    }
    if (s_reentry_requires_newer) {
        if (!state_sequence_after(
                message->sequence,
                s_session_sequence_floor)) {
            return;
        }
        s_reentry_requires_newer = false;
    }
    const uint32_t sequence_baseline =
        s_deferred_state_valid
            ? s_deferred_state.sequence
            : s_state_sequence;
    if (s_state_seen &&
        !state_sequence_at_or_after(
            message->sequence, sequence_baseline)) {
        return;
    }
    const app_ui_wallpaper_state_t *next =
        &message->payload.wallpaper;
    if (wallpaper_view_interaction_active() &&
        next->exit_requested == 0U && next->page != 0U) {
        const uint32_t baseline =
            s_deferred_state_valid
                ? s_deferred_state.sequence
                : s_state_sequence;
        if (!state_sequence_at_or_after(
                message->sequence, baseline)) {
            return;
        }
        if (!s_deferred_state_valid ||
            state_sequence_after(
                message->sequence,
                s_deferred_state.sequence) ||
            message->sequence == s_deferred_state.sequence) {
            s_deferred_state = *message;
            s_deferred_state_valid = true;
        }
        wallpaper_runtime_state_deferred(&s_runtime, message);
        apply_interaction_semantic_ack(message);
        return;
    }
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    apply_state_message(message);
}

bool wallpaper_controller_render_icon(lv_obj_t *parent)
{
    return wallpaper_view_render_icon(parent);
}
