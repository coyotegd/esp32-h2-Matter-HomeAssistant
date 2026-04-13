/*
 * This example code is in the Public Domain (or CC0 licensed, at your option.)
 *
 * Unless required by applicable law or agreed to in writing, this software is
 * distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * either express or implied.
 */

#include <esp_log.h>
#include <stdlib.h>
#include <string.h>

#include <esp_matter.h>
#include <app_driver.h>
#include <common_macros.h>
#include <app/reporting/reporting.h>
#include <platform/PlatformManager.h>

/* Device HAL — provided by esp32h2_devkit_c device layer */
#include <device.h>
#include <led_driver.h>
#include <button_gpio.h>

using namespace chip::app::Clusters;
using namespace esp_matter;

static const char *TAG = "app_driver";
extern uint16_t light_endpoint_id;

/* --------------------------------------------------------------------------
 * Matter-thread state push — all attribute updates happen in one callback
 * so the subscription engine sees everything atomically.
 * -------------------------------------------------------------------------- */
struct matter_state_t {
    bool     on;
    bool     update_color;   /* false = only push on/off + level */
    uint8_t  matter_level;   /* 0-254 */
    uint8_t  matter_hue;     /* 0-254 */
    uint8_t  matter_sat;     /* 0-254 */
};

/* Heap-allocated by the caller, freed here after use. */
static void push_state_on_matter_thread(intptr_t arg)
{
    matter_state_t *s = reinterpret_cast<matter_state_t *>(arg);
    esp_matter_attr_val_t val;

    /* OnOff */
    val = esp_matter_bool(s->on);
    attribute::set_val(light_endpoint_id, OnOff::Id,
                       OnOff::Attributes::OnOff::Id, &val, false);
    MatterReportingAttributeChangeCallback(
        (chip::EndpointId)light_endpoint_id,
        (chip::ClusterId)OnOff::Id,
        (chip::AttributeId)OnOff::Attributes::OnOff::Id);

    if (s->on) {
        /* CurrentLevel — nullable attribute, must use esp_matter_nullable_uint8 */
        val = esp_matter_nullable_uint8(s->matter_level);
        attribute::set_val(light_endpoint_id, LevelControl::Id,
                           LevelControl::Attributes::CurrentLevel::Id, &val, false);
        MatterReportingAttributeChangeCallback(
            (chip::EndpointId)light_endpoint_id,
            (chip::ClusterId)LevelControl::Id,
            (chip::AttributeId)LevelControl::Attributes::CurrentLevel::Id);

        if (s->update_color) {
            /* ColorMode + EnhancedColorMode */
            val = esp_matter_uint8(
                (uint8_t)ColorControl::ColorMode::kCurrentHueAndCurrentSaturation);
            attribute::set_val(light_endpoint_id, ColorControl::Id,
                               ColorControl::Attributes::ColorMode::Id, &val, false);
            MatterReportingAttributeChangeCallback(
                (chip::EndpointId)light_endpoint_id,
                (chip::ClusterId)ColorControl::Id,
                (chip::AttributeId)ColorControl::Attributes::ColorMode::Id);

            attribute::set_val(light_endpoint_id, ColorControl::Id,
                               ColorControl::Attributes::EnhancedColorMode::Id, &val, false);
            MatterReportingAttributeChangeCallback(
                (chip::EndpointId)light_endpoint_id,
                (chip::ClusterId)ColorControl::Id,
                (chip::AttributeId)ColorControl::Attributes::EnhancedColorMode::Id);

            /* CurrentHue */
            val = esp_matter_uint8(s->matter_hue);
            attribute::set_val(light_endpoint_id, ColorControl::Id,
                               ColorControl::Attributes::CurrentHue::Id, &val, false);
            MatterReportingAttributeChangeCallback(
                (chip::EndpointId)light_endpoint_id,
                (chip::ClusterId)ColorControl::Id,
                (chip::AttributeId)ColorControl::Attributes::CurrentHue::Id);

            /* CurrentSaturation */
            val = esp_matter_uint8(s->matter_sat);
            attribute::set_val(light_endpoint_id, ColorControl::Id,
                               ColorControl::Attributes::CurrentSaturation::Id, &val, false);
            MatterReportingAttributeChangeCallback(
                (chip::EndpointId)light_endpoint_id,
                (chip::ClusterId)ColorControl::Id,
                (chip::AttributeId)ColorControl::Attributes::CurrentSaturation::Id);
        }
    }

    free(s);
}

/* Store the last XY coordinates so both components are available when either
 * CurrentX or CurrentY is updated individually */
static uint16_t s_current_x = 0;
static uint16_t s_current_y = 0;

/* --------------------------------------------------------------------------
 * LED driver helpers — remap Matter attribute ranges to driver ranges
 * -------------------------------------------------------------------------- */

static esp_err_t app_driver_light_set_power(led_driver_handle_t handle,
                                            esp_matter_attr_val_t *val)
{
    return led_driver_set_power(handle, val->val.b);
}

static esp_err_t app_driver_light_set_brightness(led_driver_handle_t handle,
                                                 esp_matter_attr_val_t *val)
{
    int value = REMAP_TO_RANGE(val->val.u8, MATTER_BRIGHTNESS, STANDARD_BRIGHTNESS);
    return led_driver_set_brightness(handle, value);
}

static esp_err_t app_driver_light_set_hue(led_driver_handle_t handle,
                                          esp_matter_attr_val_t *val)
{
    int value = REMAP_TO_RANGE(val->val.u8, MATTER_HUE, STANDARD_HUE);
    return led_driver_set_hue(handle, value);
}

static esp_err_t app_driver_light_set_saturation(led_driver_handle_t handle,
                                                  esp_matter_attr_val_t *val)
{
    int value = REMAP_TO_RANGE(val->val.u8, MATTER_SATURATION, STANDARD_SATURATION);
    return led_driver_set_saturation(handle, value);
}

static esp_err_t app_driver_light_set_temperature(led_driver_handle_t handle,
                                                   esp_matter_attr_val_t *val)
{
    uint32_t value = REMAP_TO_RANGE_INVERSE(val->val.u16, STANDARD_TEMPERATURE_FACTOR);
    return led_driver_set_temperature(handle, value);
}

static esp_err_t app_driver_light_set_xy(led_driver_handle_t handle,
                                         uint16_t x, uint16_t y)
{
    return led_driver_set_xy(handle, x, y);
}

/* --------------------------------------------------------------------------
 * Button callback — short press cycles: white → blue → red → yellow → off
 * Long press (≥5 s) is handled by app_reset_button_register() in app_main
 *
 * The LED is driven directly with native driver units (degrees/percent) for
 * reliability, then the full Matter colour state is synced so that HA and
 * other controllers always see the correct attribute values.
 * -------------------------------------------------------------------------- */
struct color_step_t {
    bool     on;
    uint16_t hue_deg;  /* 0-360° — native unit for led_driver_set_hue()        */
    uint8_t  sat_pct;  /* 0-100% — native unit for led_driver_set_saturation() */
    uint8_t  bri_pct;  /* 0-100% — native unit for led_driver_set_brightness() */
};

static const color_step_t s_color_cycle[] = {
    { true,   0,   0, 100 },  /* white  — sat=0 makes hue irrelevant */
    { true, 240, 100, 100 },  /* blue                                */
    { true,   0, 100, 100 },  /* red                                 */
    { true,  60, 100, 100 },  /* yellow                              */
    { false,  0,   0,   0 },  /* off                                 */
};
#define COLOR_CYCLE_COUNT (sizeof(s_color_cycle) / sizeof(s_color_cycle[0]))

/* Starts at 0 (white) to match the boot state */
static uint8_t s_color_step = 0;

/* Brightness levels for double-click cycling (driver percent, 0-100) */
static const uint8_t s_brightness_levels[] = {10, 30, 50, 75, 100};
#define BRIGHTNESS_LEVEL_COUNT (sizeof(s_brightness_levels) / sizeof(s_brightness_levels[0]))
static uint8_t s_brightness_idx = BRIGHTNESS_LEVEL_COUNT - 1; /* Start at 100% */

static void app_driver_button_cycle_cb(void *arg, void *data)
{
    s_color_step = (s_color_step + 1) % COLOR_CYCLE_COUNT;
    const color_step_t *step = &s_color_cycle[s_color_step];

    /* Preserve current brightness across colour changes */
    uint8_t bri_pct = s_brightness_levels[s_brightness_idx];

    ESP_LOGI(TAG, "Button cycle: step %u  on=%d  hue=%u°  sat=%u%%  bri=%u%%",
             s_color_step, step->on, step->hue_deg, step->sat_pct, bri_pct);

    /* --- 1. Drive the LED hardware directly (native units) ------------- */
    led_driver_handle_t led = (led_driver_handle_t)
        endpoint::get_priv_data(light_endpoint_id);

    if (step->on) {
        led_driver_set_hue(led, step->hue_deg);
        led_driver_set_saturation(led, step->sat_pct);
        led_driver_set_brightness(led, bri_pct);
    }
    led_driver_set_power(led, step->on);

    /* --- 2. Push full state to Matter thread in one atomic callback --- */
    matter_state_t *ms = (matter_state_t *)calloc(1, sizeof(matter_state_t));
    if (ms) {
        ms->on           = step->on;
        ms->update_color = step->on;
        ms->matter_level = (uint8_t)((bri_pct * MATTER_BRIGHTNESS) / STANDARD_BRIGHTNESS);
        ms->matter_hue   = (uint8_t)((step->hue_deg * MATTER_HUE) / STANDARD_HUE);
        ms->matter_sat   = (uint8_t)((step->sat_pct * MATTER_SATURATION) / STANDARD_SATURATION);
        chip::DeviceLayer::PlatformMgr().ScheduleWork(
            push_state_on_matter_thread, (intptr_t)ms);
    }
}

/* Double-click callback — step brightness 10→30→50→75→100→10→…
 * If the light is off, turns it on at the new level in the colour it was last
 * showing (s_color_step is left unchanged so single-click continues correctly). */
static void app_driver_button_brightness_cb(void *arg, void *data)
{
    s_brightness_idx = (s_brightness_idx + 1) % BRIGHTNESS_LEVEL_COUNT;
    uint8_t bri_pct = s_brightness_levels[s_brightness_idx];
    ESP_LOGI(TAG, "Button double-click: brightness → %u%%", bri_pct);

    led_driver_handle_t led = (led_driver_handle_t)
        endpoint::get_priv_data(light_endpoint_id);

    led_driver_set_brightness(led, bri_pct);

    /* If we were in the off step, turn the LED on and go to the white step */
    bool was_off = (s_color_step == COLOR_CYCLE_COUNT - 1);
    bool need_color = false;
    const color_step_t *cur_step = &s_color_cycle[s_color_step];
    if (was_off) {
        s_color_step = 0;
        cur_step = &s_color_cycle[0];
        led_driver_set_hue(led, cur_step->hue_deg);
        led_driver_set_saturation(led, cur_step->sat_pct);
        led_driver_set_power(led, true);
        need_color = true;
    }

    /* Push full state atomically on the Matter thread */
    matter_state_t *ms = (matter_state_t *)calloc(1, sizeof(matter_state_t));
    if (ms) {
        ms->on           = true;
        ms->update_color = need_color;
        ms->matter_level = (uint8_t)((bri_pct * MATTER_BRIGHTNESS) / STANDARD_BRIGHTNESS);
        ms->matter_hue   = (uint8_t)((cur_step->hue_deg * MATTER_HUE) / STANDARD_HUE);
        ms->matter_sat   = (uint8_t)((cur_step->sat_pct * MATTER_SATURATION) / STANDARD_SATURATION);
        chip::DeviceLayer::PlatformMgr().ScheduleWork(
            push_state_on_matter_thread, (intptr_t)ms);
    }
}

/* --------------------------------------------------------------------------
 * Public API: dispatch attribute update to the correct LED driver call
 * -------------------------------------------------------------------------- */
esp_err_t app_driver_attribute_update(app_driver_handle_t driver_handle,
                                      uint16_t endpoint_id,
                                      uint32_t cluster_id,
                                      uint32_t attribute_id,
                                      esp_matter_attr_val_t *val)
{
    esp_err_t err = ESP_OK;

    if (endpoint_id != light_endpoint_id) {
        return ESP_OK;
    }

    led_driver_handle_t handle = (led_driver_handle_t)driver_handle;

    if (cluster_id == OnOff::Id) {
        if (attribute_id == OnOff::Attributes::OnOff::Id) {
            err = app_driver_light_set_power(handle, val);
        }
    } else if (cluster_id == LevelControl::Id) {
        if (attribute_id == LevelControl::Attributes::CurrentLevel::Id) {
            err = app_driver_light_set_brightness(handle, val);
        }
    } else if (cluster_id == ColorControl::Id) {
        if (attribute_id == ColorControl::Attributes::CurrentHue::Id) {
            err = app_driver_light_set_hue(handle, val);
        } else if (attribute_id == ColorControl::Attributes::CurrentSaturation::Id) {
            err = app_driver_light_set_saturation(handle, val);
        } else if (attribute_id == ColorControl::Attributes::ColorTemperatureMireds::Id) {
            err = app_driver_light_set_temperature(handle, val);
        } else if (attribute_id == ColorControl::Attributes::CurrentX::Id) {
            s_current_x = val->val.u16;
            err = app_driver_light_set_xy(handle, s_current_x, s_current_y);
        } else if (attribute_id == ColorControl::Attributes::CurrentY::Id) {
            s_current_y = val->val.u16;
            err = app_driver_light_set_xy(handle, s_current_x, s_current_y);
        }
    }

    return err;
}

/* --------------------------------------------------------------------------
 * Public API: read current data-model values and push them to the LED driver
 * -------------------------------------------------------------------------- */
esp_err_t app_driver_light_set_defaults(uint16_t endpoint_id)
{
    esp_err_t err = ESP_OK;

    void *priv_data = endpoint::get_priv_data(endpoint_id);
    led_driver_handle_t handle = (led_driver_handle_t)priv_data;
    esp_matter_attr_val_t val  = esp_matter_invalid(NULL);
    attribute_t *attribute;

    /* Brightness */
    attribute = attribute::get(endpoint_id, LevelControl::Id,
                               LevelControl::Attributes::CurrentLevel::Id);
    attribute::get_val(attribute, &val);
    err |= app_driver_light_set_brightness(handle, &val);

    /* Color — select the correct path based on the stored color mode */
    attribute = attribute::get(endpoint_id, ColorControl::Id,
                               ColorControl::Attributes::ColorMode::Id);
    attribute::get_val(attribute, &val);

    if (val.val.u8 == (uint8_t)ColorControl::ColorMode::kCurrentHueAndCurrentSaturation) {
        attribute = attribute::get(endpoint_id, ColorControl::Id,
                                   ColorControl::Attributes::CurrentHue::Id);
        attribute::get_val(attribute, &val);
        err |= app_driver_light_set_hue(handle, &val);

        attribute = attribute::get(endpoint_id, ColorControl::Id,
                                   ColorControl::Attributes::CurrentSaturation::Id);
        attribute::get_val(attribute, &val);
        err |= app_driver_light_set_saturation(handle, &val);

    } else if (val.val.u8 == (uint8_t)ColorControl::ColorMode::kColorTemperature) {
        attribute = attribute::get(endpoint_id, ColorControl::Id,
                                   ColorControl::Attributes::ColorTemperatureMireds::Id);
        attribute::get_val(attribute, &val);
        err |= app_driver_light_set_temperature(handle, &val);

    } else if (val.val.u8 == (uint8_t)ColorControl::ColorMode::kCurrentXAndCurrentY) {
        attribute = attribute::get(endpoint_id, ColorControl::Id,
                                   ColorControl::Attributes::CurrentX::Id);
        attribute::get_val(attribute, &val);
        s_current_x = val.val.u16;

        attribute = attribute::get(endpoint_id, ColorControl::Id,
                                   ColorControl::Attributes::CurrentY::Id);
        attribute::get_val(attribute, &val);
        s_current_y = val.val.u16;

        err |= app_driver_light_set_xy(handle, s_current_x, s_current_y);
    } else {
        ESP_LOGW(TAG, "Unsupported color mode: %u", val.val.u8);
    }

    /* Power (last — so the LED state is correct after color is applied) */
    attribute = attribute::get(endpoint_id, OnOff::Id, OnOff::Attributes::OnOff::Id);
    attribute::get_val(attribute, &val);
    err |= app_driver_light_set_power(handle, &val);

    return err;
}

/* --------------------------------------------------------------------------
 * Public API: hardware initialization
 * -------------------------------------------------------------------------- */

app_driver_handle_t app_driver_light_init()
{
    /* Uses the esp32h2_devkit_c device HAL:
     *   GPIO8 = WS2812 data line (RMT channel 0) */
    led_driver_config_t config = led_driver_get_config();
    led_driver_handle_t handle = led_driver_init(&config);
    return (app_driver_handle_t)handle;
}

app_driver_handle_t app_driver_button_init()
{
    /* Uses the esp32h2_devkit_c device HAL:
     *   GPIO9 = BOOT button, active-low */
    button_handle_t handle = NULL;
    const button_config_t btn_cfg = {0};
    const button_gpio_config_t btn_gpio_cfg = button_driver_get_config();

    if (iot_button_new_gpio_device(&btn_cfg, &btn_gpio_cfg, &handle) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create button device");
        return NULL;
    }

    /* Single click  → cycle colours / on-off
     * Double click  → step brightness 20→40→60→80→100→20→…
     * 5 s hold      → factory reset (registered by app_reset_button_register) */
    iot_button_register_cb(handle, BUTTON_SINGLE_CLICK, NULL,
                           app_driver_button_cycle_cb, NULL);
    iot_button_register_cb(handle, BUTTON_DOUBLE_CLICK, NULL,
                           app_driver_button_brightness_cb, NULL);
    return (app_driver_handle_t)handle;
}
