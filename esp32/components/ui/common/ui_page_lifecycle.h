#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *page_name;
    void (*will_leave)(void);
    void (*did_enter)(void);
} ui_page_lifecycle_resident_t;

typedef struct {
    void (*will_leave)(const char *page_name, void *context);
    void (*did_enter)(const char *page_name, void *context);
    void *context;
} ui_page_lifecycle_global_t;

void ui_page_lifecycle_install(
    const ui_page_lifecycle_resident_t *resident);
void ui_page_lifecycle_install_global(
    const ui_page_lifecycle_global_t *global);

#ifdef __cplusplus
}
#endif
