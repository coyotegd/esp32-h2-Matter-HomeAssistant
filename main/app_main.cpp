/*
 * This example code is in the Public Domain (or CC0 licensed, at your option.)
 *
 * Unless required by applicable law or agreed to in writing, this software is
 * distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * either express or implied.
 */

#include <esp_err.h>
#include <esp_log.h>
#include <nvs_flash.h>

#include <esp_matter.h>
#include <esp_matter_console.h>
#include <esp_matter_ota.h>

#include <common_macros.h>
#include <app_driver.h>
#include <app_reset.h>

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
#include <platform/ESP32/OpenthreadLauncher.h>
#include <esp_openthread_types.h>

#define ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG()                  \
    {                                                          \
        .radio_mode = RADIO_MODE_NATIVE,                       \
    }

#define ESP_OPENTHREAD_DEFAULT_HOST_CONFIG()                   \
    {                                                          \
        .host_connection_mode = HOST_CONNECTION_MODE_NONE,     \
    }

#define ESP_OPENTHREAD_DEFAULT_PORT_CONFIG()                                        \
    {                                                                               \
        .storage_partition_name = "nvs", .netif_queue_size = 10,                    \
        .task_queue_size = 10,                                                      \
    }
#endif /* CHIP_DEVICE_CONFIG_ENABLE_THREAD */

#include <app/server/CommissioningWindowManager.h>
#include <app/server/Server.h>

static const char *TAG = "app_main";
uint16_t light_endpoint_id = 0;

using namespace esp_matter;
using namespace esp_matter::attribute;
using namespace esp_matter::endpoint;
using namespace chip::app::Clusters;

constexpr auto k_timeout_seconds = 300;

/* --------------------------------------------------------------------------
 * Device-layer event callback
 * -------------------------------------------------------------------------- */
static void app_event_cb(const ChipDeviceEvent *event, intptr_t arg)
{
    switch (event->Type) {

    case chip::DeviceLayer::DeviceEventType::kInterfaceIpAddressChanged:
        ESP_LOGI(TAG, "Interface IP Address changed");
        break;

    case chip::DeviceLayer::DeviceEventType::kCommissioningComplete:
        ESP_LOGI(TAG, "Commissioning complete");
        break;

    case chip::DeviceLayer::DeviceEventType::kFailSafeTimerExpired:
        ESP_LOGI(TAG, "Commissioning failed, fail safe timer expired");
        break;

    case chip::DeviceLayer::DeviceEventType::kCommissioningSessionStarted:
        ESP_LOGI(TAG, "Commissioning session started");
        break;

    case chip::DeviceLayer::DeviceEventType::kCommissioningSessionStopped:
        ESP_LOGI(TAG, "Commissioning session stopped");
        break;

    case chip::DeviceLayer::DeviceEventType::kCommissioningWindowOpened:
        ESP_LOGI(TAG, "Commissioning window opened");
        break;

    case chip::DeviceLayer::DeviceEventType::kCommissioningWindowClosed:
        ESP_LOGI(TAG, "Commissioning window closed");
        break;

    case chip::DeviceLayer::DeviceEventType::kFabricRemoved: {
        ESP_LOGI(TAG, "Fabric removed successfully");
        if (chip::Server::GetInstance().GetFabricTable().FabricCount() == 0) {
            chip::CommissioningWindowManager &commissionMgr =
                chip::Server::GetInstance().GetCommissioningWindowManager();
            constexpr auto kTimeoutSeconds =
                chip::System::Clock::Seconds16(k_timeout_seconds);
            if (!commissionMgr.IsCommissioningWindowOpen()) {
                /* Re-open commissioning window via DNS-SD after last fabric removed */
                CHIP_ERROR err = commissionMgr.OpenBasicCommissioningWindow(
                    kTimeoutSeconds,
                    chip::CommissioningWindowAdvertisement::kDnssdOnly);
                if (err != CHIP_NO_ERROR) {
                    ESP_LOGE(TAG, "Failed to open commissioning window, err:%" CHIP_ERROR_FORMAT,
                             err.Format());
                }
            }
        }
        break;
    }

    case chip::DeviceLayer::DeviceEventType::kFabricWillBeRemoved:
        ESP_LOGI(TAG, "Fabric will be removed");
        break;

    case chip::DeviceLayer::DeviceEventType::kFabricUpdated:
        ESP_LOGI(TAG, "Fabric is updated");
        break;

    case chip::DeviceLayer::DeviceEventType::kFabricCommitted:
        ESP_LOGI(TAG, "Fabric is committed");
        break;

    case chip::DeviceLayer::DeviceEventType::kBLEDeinitialized:
        ESP_LOGI(TAG, "BLE deinitialized and memory reclaimed");
        break;

    default:
        break;
    }
}

/* --------------------------------------------------------------------------
 * Identify cluster callback — blink or flash to identify the device
 * -------------------------------------------------------------------------- */
static esp_err_t app_identification_cb(identification::callback_type_t type,
                                       uint16_t endpoint_id, uint8_t effect_id,
                                       uint8_t effect_variant, void *priv_data)
{
    ESP_LOGI(TAG, "Identification callback: type: %u, effect: %u, variant: %u",
             type, effect_id, effect_variant);
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * Attribute update callback — forward PRE_UPDATE events to the LED driver
 * -------------------------------------------------------------------------- */
static esp_err_t app_attribute_update_cb(attribute::callback_type_t type,
                                         uint16_t endpoint_id,
                                         uint32_t cluster_id,
                                         uint32_t attribute_id,
                                         esp_matter_attr_val_t *val,
                                         void *priv_data)
{
    esp_err_t err = ESP_OK;

    if (type == PRE_UPDATE) {
        app_driver_handle_t driver_handle = (app_driver_handle_t)priv_data;
        err = app_driver_attribute_update(driver_handle, endpoint_id,
                                         cluster_id, attribute_id, val);
    }

    return err;
}

/* --------------------------------------------------------------------------
 * app_main
 * -------------------------------------------------------------------------- */
extern "C" void app_main()
{
    /* Initialize NVS — required by Matter for attribute and fabric storage.
     * Erase and reinitialize if the partition is full or the version changed. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* Initialize LED (WS2812 on GPIO8) and button (BOOT on GPIO9) */
    app_driver_handle_t light_handle = app_driver_light_init();
    app_driver_handle_t button_handle = app_driver_button_init();
    app_reset_button_register(button_handle);

    /* Create Matter root node (endpoint 0 — Root Node device type) */
    node::config_t node_config;
    node_t *node = node::create(&node_config, app_attribute_update_cb,
                                app_identification_cb);
    ABORT_APP_ON_FAILURE(node != nullptr,
                         ESP_LOGE(TAG, "Failed to create Matter node"));

    /* Configure extended_color_light endpoint (supports on/off, brightness,
     * hue/saturation, color-temperature, and XY color) */
    extended_color_light::config_t light_config;
    light_config.on_off.on_off                                          = DEFAULT_POWER;
    light_config.on_off_lighting.start_up_on_off                       = nullptr;
    light_config.level_control.current_level                           = DEFAULT_BRIGHTNESS;
    light_config.level_control.on_level                                = DEFAULT_BRIGHTNESS;
    light_config.level_control_lighting.start_up_current_level         = DEFAULT_BRIGHTNESS;
    light_config.color_control.color_mode                              =
        (uint8_t)ColorControl::ColorMode::kCurrentHueAndCurrentSaturation;
    light_config.color_control.enhanced_color_mode                     =
        (uint8_t)ColorControl::ColorMode::kCurrentHueAndCurrentSaturation;
    light_config.color_control_color_temperature.start_up_color_temperature_mireds = nullptr;

    endpoint_t *endpoint = extended_color_light::create(node, &light_config,
                                                        ENDPOINT_FLAG_NONE,
                                                        light_handle);
    ABORT_APP_ON_FAILURE(endpoint != nullptr,
                         ESP_LOGE(TAG, "Failed to create extended color light endpoint"));

    light_endpoint_id = endpoint::get_id(endpoint);
    ESP_LOGI(TAG, "Light created with endpoint_id %d", light_endpoint_id);

    /* extended_color_light adds XY + CT features but NOT Hue/Saturation.
     * The WS2812 is RGB-only (no white channel) so CT is meaningless and
     * causes HA to show a second colour-picker.  Add the HS feature to
     * create CurrentHue/CurrentSaturation attributes and commands, then
     * override FeatureMap + ColorCapabilities to drop the CT bit. */
    cluster_t *color_cluster = cluster::get(endpoint, ColorControl::Id);
    cluster::color_control::feature::hue_saturation::config_t hs_cfg;
    hs_cfg.current_hue        = DEFAULT_HUE;
    hs_cfg.current_saturation = DEFAULT_SATURATION;
    cluster::color_control::feature::hue_saturation::add(color_cluster, &hs_cfg);

    /* Now FeatureMap = HS|XY|CT (0x19) and ColorCapabilities = HS|XY|CT.
     * Strip the CT bit so HA sees only one colour wheel. */
    esp_matter_attr_val_t cap_val;
    cap_val = esp_matter_bitmap16(0x0009);   /* HS (0x01) | XY (0x08) */
    attribute::set_val(light_endpoint_id, ColorControl::Id,
                       ColorControl::Attributes::ColorCapabilities::Id,
                       &cap_val, false);
    cap_val = esp_matter_bitmap32(0x00000009);
    attribute::set_val(light_endpoint_id, ColorControl::Id,
                       chip::app::Clusters::Globals::Attributes::FeatureMap::Id,
                       &cap_val, false);

    /* Mark attributes that change rapidly as deferred-persistence so they
     * are not written to NVS on every small step */
    attribute_t *attr;
    attr = attribute::get(light_endpoint_id, LevelControl::Id,
                          LevelControl::Attributes::CurrentLevel::Id);
    attribute::set_deferred_persistence(attr);

    attr = attribute::get(light_endpoint_id, ColorControl::Id,
                          ColorControl::Attributes::CurrentX::Id);
    attribute::set_deferred_persistence(attr);

    attr = attribute::get(light_endpoint_id, ColorControl::Id,
                          ColorControl::Attributes::CurrentY::Id);
    attribute::set_deferred_persistence(attr);

    attr = attribute::get(light_endpoint_id, ColorControl::Id,
                          ColorControl::Attributes::ColorTemperatureMireds::Id);
    attribute::set_deferred_persistence(attr);

    attr = attribute::get(light_endpoint_id, ColorControl::Id,
                          ColorControl::Attributes::CurrentHue::Id);
    attribute::set_deferred_persistence(attr);

    attr = attribute::get(light_endpoint_id, ColorControl::Id,
                          ColorControl::Attributes::CurrentSaturation::Id);
    attribute::set_deferred_persistence(attr);

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    /* Configure OpenThread platform — native 802.15.4 radio, no host connection */
    esp_openthread_platform_config_t config = {
        .radio_config = ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG(),
        .host_config  = ESP_OPENTHREAD_DEFAULT_HOST_CONFIG(),
        .port_config  = ESP_OPENTHREAD_DEFAULT_PORT_CONFIG(),
    };
    set_openthread_platform_config(&config);
#endif

    /* Start Matter stack */
    err = esp_matter::start(app_event_cb);
    ABORT_APP_ON_FAILURE(err == ESP_OK,
                         ESP_LOGE(TAG, "Failed to start Matter, err:%d", err));

#if CONFIG_ENABLE_OTA_REQUESTOR
    esp_matter_ota_requestor_init();
#endif

    /* Push data-model defaults to the LED driver */
    app_driver_light_set_defaults(light_endpoint_id);

#if CONFIG_ENABLE_CHIP_SHELL
    esp_matter::console::diagnostics_register_commands();
    esp_matter::console::factoryreset_register_commands();
    esp_matter::console::attribute_register_commands();
#if CONFIG_OPENTHREAD_CLI
    esp_matter::console::otcli_register_commands();
#endif
    esp_matter::console::init();
#endif

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
