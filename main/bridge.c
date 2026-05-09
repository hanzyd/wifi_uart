/* WiFi station Example

   This example code is in the Public Domain (or CC0 licensed, at your option.)

   Unless required by applicable law or agreed to in writing, this
   software is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
   CONDITIONS OF ANY KIND, either express or implied.
*/

#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/event_groups.h>

#include <esp_wifi.h>
#include <esp_netif.h>

#include <nvs_flash.h>

#include <lwip/sockets.h>

#include "wifi.h"
#include "kbd.h"
#include "log.h"

static void reset_task(void *pvParameters)
{
	vTaskDelay(1000 / portTICK_PERIOD_MS);

	esp_restart();

	while (1) {
		vTaskDelay(1000 / portTICK_PERIOD_MS);
	}
}

void start_reset_procedure(void)
{
	xTaskCreate(reset_task, "reset_task", 512, NULL, 1, NULL);
}

void httpd_register_for_events(void);

void app_main()
{
	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();

	nvs_flash_init();
	esp_netif_init();
	esp_event_loop_create_default();
	kbd_init();

	esp_wifi_init(&cfg);

	httpd_register_for_events();

	bool ok = wifi_start_sta_and_connect();
	if (!ok)
		wifi_start_ap();

	log_init();
}
