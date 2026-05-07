#include <string.h>
#include <esp_log.h>
#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <tinyusb.h>
#include <tinyusb_default_config.h>
#include <class/hid/hid_device.h>

#include "kbd.h"

#define KBD_STREAM_BUFFER_SIZE 256

static TaskHandle_t g_kbd_task = NULL;
static StreamBufferHandle_t g_stream;
static StaticStreamBuffer_t g_stream_struct;

#define HID_TASK_STACK_SIZE 1024
#define HID_TASK_PRIORITY 10

#define KBD_INTER_KEY_DELAY 25

static uint8_t g_buffer_storage[KBD_STREAM_BUFFER_SIZE + 1];

static const uint8_t kbd_desc_report[] = { TUD_HID_REPORT_DESC_KEYBOARD() };

// Define the total length: Config(9) + Interface(9) + HID(9) + Endpoint(7) = 34 bytes
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)

// Logitech keyboards usually use a single interface (0) and a single IN endpoint
static uint8_t const kbd_desc_configuration[] = {
	// 1. Config Descriptor: Number of Interfaces, Total Length, Attributes, Power
	TUD_CONFIG_DESCRIPTOR(1, 1, 0, CONFIG_TOTAL_LEN,
			      TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),

	// 2. HID Interface Descriptor:
	// Interface Number, String Index, Protocol (1=Keyboard), Report Descriptor Len,
	// Endpoint Address, Max Packet Size, Polling Interval
	TUD_HID_DESCRIPTOR(0, 4, HID_ITF_PROTOCOL_KEYBOARD,
			   sizeof(kbd_desc_report), 0x81, 8, 10)
};

static const char *kbd_desc_string[] = {
	// array of pointer to string descriptors
	(char[]){ 0x09, 0x04 }, // 0: supported language is English (0x0409)
	"Logitech", // 1: Manufacturer
	"Logitech USB Keyboard", // 2: Product
	"000000000001", // 3: Serial
	"Logitech HID interface", // 4: HID
};

// 1. Define your descriptor
static tusb_desc_device_t const kbd_desc_device = {
	.bLength = sizeof(tusb_desc_device_t),
	.bDescriptorType = TUSB_DESC_DEVICE,
	.bcdUSB = 0x0200,
	.bDeviceClass = 0x00,
	.bDeviceSubClass = 0x00,
	.bDeviceProtocol = 0x00,
	.bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,

	.idVendor = 0x046D, // Logitech VID
	.idProduct = 0xC312, // Logitech PID
	.bcdDevice = 0x0100,

	.iManufacturer = 0x01,
	.iProduct = 0x02,
	.iSerialNumber = 0x03,

	.bNumConfigurations = 0x01
};

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
	(void)instance;
	return kbd_desc_report;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
			       hid_report_type_t report_type, uint8_t *buffer,
			       uint16_t reqlen)
{
	(void)instance;
	(void)report_id;
	(void)report_type;
	(void)buffer;
	(void)reqlen;
	return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
			   hid_report_type_t report_type, uint8_t const *buffer,
			   uint16_t bufsize)
{
	(void)instance;
	(void)report_id;
	(void)report_type;
	(void)buffer;
	(void)bufsize;
}

// Globals for HID state
static uint8_t active_keys[6] = {0, 0, 0, 0, 0, 0};
static uint8_t active_modifiers = 0;

static void kbd_hid_code_sent(uint8_t hid_code, uint8_t action)
{
	bool is_down = (action == 1);

	if (hid_code >= 0xE0 && hid_code <= 0xE7) {
		/* Handle Modifiers */
		uint8_t bit = hid_code - 0xE0;
		if (is_down)
			active_modifiers |= (1 << bit);
		else
			active_modifiers &= ~(1 << bit);
	} else {
		/* Handle Keys */
		if (is_down) {
			for (int i = 0; i < 6; i++) {
				if (active_keys[i] == 0) {
					active_keys[i] = hid_code;
					break;
				}
			}
		} else {
			for (int i = 0; i < 6; i++) {
				if (active_keys[i] == hid_code) {
					active_keys[i] = 0;
				}
			}
		}
	}

	tud_hid_keyboard_report(0, active_modifiers, active_keys);
}

static void kbd_task(void *arg)
{
	uint8_t rx_buff[2];
	size_t recv;
	
	while (1) {
		recv = xStreamBufferReceive(g_stream, rx_buff, sizeof(rx_buff),
					    pdMS_TO_TICKS(5000));

		if (!tud_mounted())
			continue;

		if (recv < 2) {
			active_modifiers = 0;
			memset(active_keys, 0, sizeof(active_keys));
			tud_hid_keyboard_report(0, active_modifiers, active_keys);
			continue;
		}

		kbd_hid_code_sent(rx_buff[0], rx_buff[1]);
		vTaskDelay(pdMS_TO_TICKS(KBD_INTER_KEY_DELAY));
	}
}

esp_err_t kbd_init(void)
{
	tinyusb_config_t config;
	BaseType_t ok;
	esp_err_t ret;

	g_stream = xStreamBufferCreateStatic(KBD_STREAM_BUFFER_SIZE, 2,
					     g_buffer_storage,
					     &g_stream_struct);

	config = TINYUSB_DEFAULT_CONFIG();
	config.descriptor.device = &kbd_desc_device;
	config.descriptor.full_speed_config = kbd_desc_configuration;
	config.descriptor.string = kbd_desc_string;
	config.descriptor.string_count =
		sizeof(kbd_desc_string) / sizeof(kbd_desc_string[0]);

	ret = tinyusb_driver_install(&config);
	if (ret != ESP_OK)
		return ret;

	ok = xTaskCreate(kbd_task, "kbd_task", HID_TASK_STACK_SIZE, NULL,
			       HID_TASK_PRIORITY, &g_kbd_task);
	if (ok != pdPASS) {
		tinyusb_driver_uninstall();
		return ESP_ERR_NO_MEM;
	}

	return ESP_OK;
}

esp_err_t kbd_send(const char *text, size_t len)
{
	size_t sent;

	if (!text || !len)
		return ESP_ERR_INVALID_ARG;

	sent = xStreamBufferSend(g_stream, text, len, pdMS_TO_TICKS(100));
	if (sent != len)
		return ESP_ERR_NO_MEM;

	return ESP_OK;
}
