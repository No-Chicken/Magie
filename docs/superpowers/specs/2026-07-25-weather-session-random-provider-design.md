# Weather Session Random Provider Design

## Goal

Replace the eight-scene rotating demo with one generated current-weather
snapshot per Weather App session. The snapshot remains stable while the App is
open and is regenerated only after the App is closed and opened again.

## Scope

This change applies only to the ESP32 firmware Weather feature. It does not
modify the desktop Simulator and does not add Wi-Fi or an external weather
API. The random provider is a temporary implementation behind a production
provider boundary so that a real phone or network provider can replace it
without changing Domain, Controller, or View code.

## Session semantics

1. `APP_UI_CMD_OPEN_APP` starts a new Weather session.
2. The Weather task calls the provider exactly once for that session.
3. The generated snapshot is published and remains unchanged for the lifetime
   of the open session.
4. Tick processing must not rotate or regenerate weather.
5. Swipe input must not select another weather scene.
6. `APP_UI_CMD_CLOSE_APP` invalidates the session snapshot.
7. The next `APP_UI_CMD_OPEN_APP` calls the provider again and publishes a new
   snapshot.
8. `APP_UI_CMD_REQUEST_STATE` republishes the current session snapshot without
   regenerating it.

## Provider boundary

The task consumes a provider with the logical contract:

```c
typedef uint32_t (*weather_random_u32_fn)(void *context);

typedef struct {
    weather_random_u32_fn next_u32;
    void *context;
} weather_random_source_t;

bool weather_random_provider_fetch(
    const weather_random_source_t *random,
    weather_snapshot_t *output);
```

Production binds the source to `esp_random()`. Host tests inject a deterministic
sequence. No View or Controller code may call `esp_random()` directly.

The provider selects one of the existing eight weather conditions and fills a
coherent snapshot. Temperature, feels-like temperature, humidity, wind
direction, wind power, and descriptive text must stay within condition-specific
ranges. For example, snow must not generate a hot temperature and a storm must
not report calm wind.

The provider returns English copy only. It must not emit `Offline Demo`,
`Scene`, demo indices, or fixed report timestamps.

## State and UI

The existing large eight-condition animation assets remain available, but only
the selected condition is rendered during a session. The Weather state exposes
one current condition rather than a carousel position.

The View removes:

- automatic-rotation affordances;
- swipe-to-change behavior;
- carousel dots and scene counters;
- demo/service-unavailable copy when generation succeeds.

The View retains the current large weather artwork and its animation. It shows
the generated temperature, humidity, description, and metric copy in English.
Error rendering remains available for a provider failure, but a valid session
must never fall back to the old rotating demo.

## Layer ownership

- Provider: generates one coherent snapshot.
- Weather task/Domain: owns session validity and publishes snapshots.
- Controller: translates lifecycle commands and renders published state.
- View: owns LVGL objects and the selected condition animation.

The provider cannot navigate pages or touch LVGL. The View cannot generate or
mutate weather data.

## Failure handling

If generation fails on open, the task publishes an explicit Weather error
state. A state request republishes that error without silently retrying.
Closing and reopening creates a new session and retries once.

## Verification

Host tests must prove:

- one provider call on open;
- no provider call on tick or state request;
- stable values throughout an open session;
- close followed by open causes a second provider call;
- deterministic random input produces the expected condition and ranges;
- all eight conditions are reachable;
- generated fields are internally coherent;
- old automatic rotation and swipe selection are absent;
- no old demo/service-unavailable text appears in a successful snapshot.

The full firmware test suite, clean build, COM3 flash, and physical Weather
open/close acceptance are required before completion.
