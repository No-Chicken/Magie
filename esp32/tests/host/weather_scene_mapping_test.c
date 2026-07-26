#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "task_weather.h"
#include "weather_content.h"

typedef struct {
    uint32_t values[32];
    size_t index;
} mapping_random_t;

static uint32_t mapping_next(void *context)
{
    mapping_random_t *random = context;
    assert(random->index <
           sizeof(random->values) / sizeof(random->values[0]));
    return random->values[random->index++];
}

int main(void)
{
    static const weather_icon_t EXPECTED_CONDITIONS[] = {
        WEATHER_ICON_SUN,
        WEATHER_ICON_CLOUD,
        WEATHER_ICON_OVERCAST,
        WEATHER_ICON_RAIN,
        WEATHER_ICON_THUNDER,
        WEATHER_ICON_SNOW,
        WEATHER_ICON_FOG_HAZE_SAND,
        WEATHER_ICON_UNKNOWN,
    };

    for (size_t scene = 0U;
         scene < sizeof(EXPECTED_CONDITIONS) /
                     sizeof(EXPECTED_CONDITIONS[0]);
         ++scene) {
        mapping_random_t random = {0};
        random.values[0] = (uint32_t)scene;
        const weather_random_source_t source = {
            .next_u32 = mapping_next,
            .context = &random,
        };
        task_weather_t task;
        app_ui_msg_t message;
        app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
            APP_ID_WEATHER, APP_UI_CMD_OPEN_APP);

        task_weather_init(&task, source);
        assert(task_weather_handle_command(
            &task, &open, (uint64_t)scene));
        assert(task_weather_take_state(
            &task, (uint64_t)scene, &message));
        assert(message.payload.weather.condition ==
               (uint8_t)EXPECTED_CONDITIONS[scene]);
        assert(message.payload.weather.scene_index == (uint8_t)scene);
        assert(message.payload.weather.scene_count == 8U);
        assert(message.payload.weather.icon ==
               message.payload.weather.condition);
    }

    puts("EEBADGE_WEATHER_SCENE_MAPPING_OK icons=8 scenes=8");
    return 0;
}
