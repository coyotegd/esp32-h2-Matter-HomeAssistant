/*
 * This example code is in the Public Domain (or CC0 licensed, at your option.)
 *
 * Unless required by applicable law or agreed to in writing, this software is
 * distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * either express or implied.
 */

#pragma once

#include <esp_err.h>
#include <esp_matter.h>

/** Standard max values (used for remapping attributes) */
#define STANDARD_BRIGHTNESS         100
#define STANDARD_HUE                360
#define STANDARD_SATURATION         100
#define STANDARD_TEMPERATURE_FACTOR 1000000

/** Matter max values (used for remapping attributes) */
#define MATTER_BRIGHTNESS         254
#define MATTER_HUE                254
#define MATTER_SATURATION         254
#define MATTER_TEMPERATURE_FACTOR 1000000

/** Default attribute values used during initialization */
#define DEFAULT_POWER      true
#define DEFAULT_BRIGHTNESS 254
#define DEFAULT_HUE        0
#define DEFAULT_SATURATION 0    /* 0 saturation = white */

typedef void *app_driver_handle_t;

/** Initialize the WS2812 LED driver (GPIO8, RMT channel 0).
 *  @return Handle on success, NULL on failure. */
app_driver_handle_t app_driver_light_init();

/** Initialize the boot button driver (GPIO9, active-low).
 *  Short press  = cycle colors: white → blue → red → yellow → off.
 *  Long press ≥5s = factory reset.
 *  @return Handle on success, NULL on failure. */
app_driver_handle_t app_driver_button_init();

/** Dispatch a Matter attribute update to the LED driver.
 *  Called from app_attribute_update_cb() on PRE_UPDATE events. */
esp_err_t app_driver_attribute_update(app_driver_handle_t driver_handle,
                                      uint16_t endpoint_id,
                                      uint32_t cluster_id,
                                      uint32_t attribute_id,
                                      esp_matter_attr_val_t *val);

/** Apply the current data-model default values to the LED driver.
 *  Called once after esp_matter::start(). */
esp_err_t app_driver_light_set_defaults(uint16_t endpoint_id);
