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

#define KBD_INTER_KEY_DELAY 15
#define KBD_KEY_PRESS_DELAY 10

struct kbd_code {
	uint8_t code;
	uint8_t modifier;
};

#define HID_KEY(k, m)	(struct kbd_code) { .code = k, .modifier = m }

static uint8_t g_buffer_storage[KBD_STREAM_BUFFER_SIZE + 1];

static const uint8_t kbd_desc_report[] = { TUD_HID_REPORT_DESC_KEYBOARD() };

// Define the total length: Config(9) + Interface(9) + HID(9) + Endpoint(7) = 34 bytes
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)

// Logitech keyboards usually use a single interface (0) and a single IN endpoint
uint8_t const kbd_desc_configuration[] = {
	// 1. Config Descriptor: Number of Interfaces, Total Length, Attributes, Power
	TUD_CONFIG_DESCRIPTOR(1, 1, 0, CONFIG_TOTAL_LEN,
			      TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),

	// 2. HID Interface Descriptor:
	// Interface Number, String Index, Protocol (1=Keyboard), Report Descriptor Len,
	// Endpoint Address, Max Packet Size, Polling Interval
	TUD_HID_DESCRIPTOR(0, 4, HID_ITF_PROTOCOL_KEYBOARD,
			   sizeof(kbd_desc_report), 0x81, 8, 10)
};

const char *kbd_desc_string[] = {
	// array of pointer to string descriptors
	(char[]){ 0x09, 0x04 }, // 0: supported language is English (0x0409)
	"Logitech", // 1: Manufacturer
	"Logitech USB Keyboard", // 2: Product
	"000000000001", // 3: Serial
	"Logitech HID interface", // 4: HID
};

// 1. Define your descriptor
tusb_desc_device_t const kbd_desc_device = {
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

static struct kbd_code ascii_to_hid_lookup(uint8_t symbol)
{
	uint8_t shift_modifier = KEYBOARD_MODIFIER_LEFTSHIFT;

	if (symbol >= 'a' && symbol <= 'z') {
		static const uint8_t lowercase_keys[] = {
			HID_KEY_A, HID_KEY_B, HID_KEY_C, HID_KEY_D, HID_KEY_E,
			HID_KEY_F, HID_KEY_G, HID_KEY_H, HID_KEY_I, HID_KEY_J,
			HID_KEY_K, HID_KEY_L, HID_KEY_M, HID_KEY_N, HID_KEY_O,
			HID_KEY_P, HID_KEY_Q, HID_KEY_R, HID_KEY_S, HID_KEY_T,
			HID_KEY_U, HID_KEY_V, HID_KEY_W, HID_KEY_X, HID_KEY_Y,
			HID_KEY_Z
		};
		return HID_KEY(lowercase_keys[symbol - 'a'], 0);
	}
	if (symbol >= 'A' && symbol <= 'Z') {
		static const uint8_t uppercase_keys[] = {
			HID_KEY_A, HID_KEY_B, HID_KEY_C, HID_KEY_D, HID_KEY_E,
			HID_KEY_F, HID_KEY_G, HID_KEY_H, HID_KEY_I, HID_KEY_J,
			HID_KEY_K, HID_KEY_L, HID_KEY_M, HID_KEY_N, HID_KEY_O,
			HID_KEY_P, HID_KEY_Q, HID_KEY_R, HID_KEY_S, HID_KEY_T,
			HID_KEY_U, HID_KEY_V, HID_KEY_W, HID_KEY_X, HID_KEY_Y,
			HID_KEY_Z
		};
		return HID_KEY(uppercase_keys[symbol - 'A'], shift_modifier);
	}
	if (symbol >= '0' && symbol <= '9') {
		static const uint8_t digit_keys[] = {
			HID_KEY_0, HID_KEY_1, HID_KEY_2, HID_KEY_3, HID_KEY_4,
			HID_KEY_5, HID_KEY_6, HID_KEY_7, HID_KEY_8, HID_KEY_9
		};
		return HID_KEY(digit_keys[symbol - '0'], 0);
	}

	switch (symbol) {
	case 0x12:
		return HID_KEY(HID_KEY_DELETE, KEYBOARD_MODIFIER_LEFTCTRL|KEYBOARD_MODIFIER_LEFTALT);
	case ' ':
		return HID_KEY(HID_KEY_SPACE, 0);
	case '\n':
		return HID_KEY(HID_KEY_ENTER, 0);
	case '\t':
		return HID_KEY(HID_KEY_TAB, 0);
	case '-':
		return HID_KEY(HID_KEY_MINUS, 0);
	case '=':
		return HID_KEY(HID_KEY_EQUAL, 0);
	case '[':
		return HID_KEY(HID_KEY_BRACKET_LEFT, 0);
	case ']':
		return HID_KEY(HID_KEY_BRACKET_RIGHT, 0);
	case '\\':
		return HID_KEY(HID_KEY_BACKSLASH, 0);
	case ';':
		return HID_KEY(HID_KEY_SEMICOLON, 0);
	case '\'':
		return HID_KEY(HID_KEY_APOSTROPHE, 0);
	case '`':
		return HID_KEY(HID_KEY_GRAVE, 0);
	case ',':
		return HID_KEY(HID_KEY_COMMA, 0);
	case '.':
		return HID_KEY(HID_KEY_PERIOD, 0);
	case '/':
		return HID_KEY(HID_KEY_SLASH, 0);
	case '!':
		return HID_KEY(HID_KEY_1, shift_modifier);
	case '@':
		return HID_KEY(HID_KEY_2, shift_modifier);
	case '#':
		return HID_KEY(HID_KEY_3, shift_modifier);
	case '$':
		return HID_KEY(HID_KEY_4, shift_modifier);
	case '%':
		return HID_KEY(HID_KEY_5, shift_modifier);
	case '^':
		return HID_KEY(HID_KEY_6, shift_modifier);
	case '&':
		return HID_KEY(HID_KEY_7, shift_modifier);
	case '*':
		return HID_KEY(HID_KEY_8, shift_modifier);
	case '(':
		return HID_KEY(HID_KEY_9, shift_modifier);
	case ')':
		return HID_KEY(HID_KEY_0, shift_modifier);
	case '_':
		return HID_KEY(HID_KEY_MINUS, shift_modifier);
	case '+':
		return HID_KEY(HID_KEY_EQUAL, shift_modifier);
	case '{':
		return HID_KEY(HID_KEY_BRACKET_LEFT, shift_modifier);
	case '}':
		return HID_KEY(HID_KEY_BRACKET_RIGHT, shift_modifier);
	case '|':
		return HID_KEY(HID_KEY_BACKSLASH, shift_modifier);
	case ':':
		return HID_KEY(HID_KEY_SEMICOLON, shift_modifier);
	case '"':
		return HID_KEY(HID_KEY_APOSTROPHE, shift_modifier);
	case '~':
		return HID_KEY(HID_KEY_GRAVE, shift_modifier);
	case '<':
		return HID_KEY(HID_KEY_COMMA, shift_modifier);
	case '>':
		return HID_KEY(HID_KEY_PERIOD, shift_modifier);
	case '?':
		return HID_KEY(HID_KEY_SLASH, shift_modifier);
	default:
		return HID_KEY(0, 0);
	}
}

static esp_err_t usb_send_key(uint8_t modifier, uint8_t keycode)
{
	uint8_t scan_code[6] = {keycode, 0, 0, 0, 0, 0};
	uint8_t release_code[6] = {0, 0, 0, 0, 0, 0};

	if (!tud_mounted() || !tud_hid_ready())
		return ESP_ERR_INVALID_STATE;

	tud_hid_keyboard_report(0, modifier, scan_code);

	vTaskDelay(pdMS_TO_TICKS(KBD_KEY_PRESS_DELAY));

	tud_hid_keyboard_report(0, 0, release_code);

	vTaskDelay(pdMS_TO_TICKS(KBD_KEY_PRESS_DELAY));

	return ESP_OK;
}

static void kbd_task(void *arg)
{
	uint8_t rx_buff[64], symbol;
	struct kbd_code key;
	size_t recv, idx;
	
	while (1) {
		recv = xStreamBufferReceive(g_stream, rx_buff, sizeof(rx_buff),
					    pdMS_TO_TICKS(5000));

		if (!tud_mounted())
			continue;

		if (recv <= 0) {
			tud_hid_keyboard_report(0, 0, NULL);
			continue;
		}

		for (idx = 0; idx < recv; idx++) {
			symbol = rx_buff[idx];

			if (!tud_mounted())
				break;

			key = ascii_to_hid_lookup(symbol);
			if (key.code == 0)
				continue;

			usb_send_key(key.modifier, key.code);

			vTaskDelay(pdMS_TO_TICKS(KBD_INTER_KEY_DELAY));
		}
	}
}

esp_err_t kbd_init(void)
{
	tinyusb_config_t config;
	BaseType_t ok;
	esp_err_t ret;

	g_stream = xStreamBufferCreateStatic(KBD_STREAM_BUFFER_SIZE, 1,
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

esp_err_t kbd_send(const char *text, int len)
{
	size_t sent;

	if (!text || !len)
		return ESP_ERR_INVALID_ARG;

	sent = xStreamBufferSend(g_stream, text, len, pdMS_TO_TICKS(100));
	if (sent != len)
		return ESP_ERR_NO_MEM;

	return ESP_OK;
}
