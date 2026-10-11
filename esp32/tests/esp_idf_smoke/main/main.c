/* Link-only smoke app. This artifact is never flashed by this test. */
#include "tinyrt_package.h"
void app_main(void) {
    tinyrt_package_metadata_t metadata;
    (void)tinyrt_package_inspect(NULL,NULL,0,0,&metadata);
}
