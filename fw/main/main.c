/*
 * fw main — thin platform shell for the portable app.
 */

#include "hal.h"

#include "esp_log.h"

static const char *TAG = "fw";

void app_main(void)
{
    ESP_LOGI(TAG, "paper fw starting");
    hal_init();
    app_run();   /* does not return on the firmware */
}
