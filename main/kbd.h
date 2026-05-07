#ifndef __KBD_H__
#define __KBD_H__

#include <esp_err.h>

esp_err_t kbd_init(void);
esp_err_t kbd_send(const char *text, size_t len);

#endif