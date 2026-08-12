#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *page_name;
    void (*will_leave)(void);
    void (*did_enter)(void);
} ui_page_lifecycle_resident_t;

void ui_page_lifecycle_install(
    const ui_page_lifecycle_resident_t *resident);

#ifdef __cplusplus
}
#endif
