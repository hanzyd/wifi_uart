#ifndef __LOG_H__
#define __LOG_H__

#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>


#define ITEM_SIZE (64 - sizeof(size_t))

struct log_msg {
	size_t len;
	char buf[ITEM_SIZE];
};

void log_init(void);
void log_send(const struct log_msg *msg);

static inline int log_printf(const char *format, ...) __attribute__ ((format (printf, 1, 2)));

static inline int log_printf(const char *format, ...)
{
	struct log_msg msg;
	va_list args;
	int len;

	va_start(args, format);

    len = vsnprintf(msg.buf, sizeof(msg.buf), format, args);

    va_end(args);

	if (len > 0) {
		msg.len = len;
		log_send(&msg);
	}

	return len;
}

#endif /* __LOG_H__ */