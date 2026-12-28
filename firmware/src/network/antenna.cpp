#include "network/antenna.h"

#include "common/wire_limits.h"
#include "sdkconfig.h"

#if CONFIG_ZERO_BOARD
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

// GPIO26 drives the C5-Zero's antenna switch: low selects the onboard antenna, high the IPEX
// connector.
#define ANTENNA_GPIO GPIO_NUM_26

#if CONFIG_ZERO_BOARD_EXTERNAL_ANTENNA
#define ANTENNA_DEFAULT ANTENNA_EXTERNAL
#else
#define ANTENNA_DEFAULT ANTENNA_ONBOARD
#endif

static const char* TAG = "antenna";
static volatile uint8_t current;

static bool valid(uint32_t antenna)
{
    return antenna == ANTENNA_ONBOARD || antenna == ANTENNA_EXTERNAL;
}

static const char* name(uint32_t antenna)
{
    return antenna == ANTENNA_EXTERNAL ? "external (IPEX)" : "onboard";
}

// ANTENNA_FIXED if the PC never chose one.
static uint8_t load(void)
{
    nvs_handle_t store;
    if (nvs_open("toffee", NVS_READONLY, &store) != ESP_OK)
        return ANTENNA_FIXED;
    uint8_t antenna = ANTENNA_FIXED;
    const esp_err_t result = nvs_get_u8(store, "antenna", &antenna);
    nvs_close(store);
    return result == ESP_OK && valid(antenna) ? antenna : (uint8_t)ANTENNA_FIXED;
}

static esp_err_t save(uint8_t antenna)
{
    nvs_handle_t store;
    esp_err_t result = nvs_open("toffee", NVS_READWRITE, &store);
    if (result != ESP_OK)
        return result;
    result = nvs_set_u8(store, "antenna", antenna);
    if (result == ESP_OK)
        result = nvs_commit(store);
    nvs_close(store);
    return result;
}

void antenna_start(void)
{
    const uint8_t saved = load();
    current = saved == ANTENNA_FIXED ? (uint8_t)ANTENNA_DEFAULT : saved;
    ESP_ERROR_CHECK(gpio_reset_pin(ANTENNA_GPIO));
    ESP_ERROR_CHECK(gpio_set_level(ANTENNA_GPIO, current == ANTENNA_EXTERNAL));
    ESP_ERROR_CHECK(gpio_set_direction(ANTENNA_GPIO, GPIO_MODE_OUTPUT));
    ESP_LOGI(TAG, "C5-Zero antenna: %s", name(current));
}

void antenna_select(uint32_t antenna)
{
    if (!valid(antenna) || antenna == current)
        return;
    if (const esp_err_t result = save((uint8_t)antenna); result != ESP_OK)
    {
        ESP_LOGW(TAG, "Could not save the antenna, keeping the one in use: %s",
                 esp_err_to_name(result));
        return;
    }
    // Switching while Wi-Fi transmits can stall every send for seconds or for good, although the
    // GamePad's packets still arrive. So the choice only takes effect before Wi-Fi starts.
    ESP_LOGW(TAG, "The PC chose the antenna: %s. Restarting to use it", name(antenna));
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_restart();
}

uint8_t antenna_current(void) { return current; }
#else
void antenna_start(void) {}
void antenna_select(uint32_t antenna) { (void)antenna; }
uint8_t antenna_current(void) { return ANTENNA_FIXED; }
#endif
