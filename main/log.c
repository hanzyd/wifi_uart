
#include <stdint.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

#include <esp_wifi.h>
#include <esp_netif.h>

#include <lwip/sockets.h>

#include "log.h"

#define SRV_PORT 8888
#define QUEUE_LENGTH 10

static QueueHandle_t g_queue;
static StaticQueue_t g_static_queue;
static uint8_t g_queue_storage[QUEUE_LENGTH * sizeof(struct log_msg)];

static int server_sock_init(int backlog)
{
	struct sockaddr_in srv_addr;
	int srv_sock;

	srv_addr.sin_family = AF_INET;
	srv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
	srv_addr.sin_port = htons(SRV_PORT);

	srv_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (srv_sock < 0)
		return -1;

	// int opt = 1;
	// setsockopt(srv_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(int));
	// setsockopt(srv_sock, SOL_SOCKET, TCP_NODELAY, &opt, sizeof(int));

	int err =
		bind(srv_sock, (struct sockaddr *)&srv_addr, sizeof(srv_addr));
	if (err != 0) {
		close(srv_sock);
		return -1;
	}

	err = listen(srv_sock, backlog);
	if (err != 0) {
		close(srv_sock);
		return -1;
	}

	// fcntl(srv_sock, F_SETFL, O_NONBLOCK);

	return srv_sock;
}

static bool client_sock_write(int sock, const char *buff, size_t len)
{
	ssize_t sent;
	size_t offs;
	int retry;
	bool ok;

	ok = true;
	retry = 0;

	for (sent = offs = 0; offs < len; offs += sent) {
		sent = send(sock, &buff[offs], len - offs, 0);
		if (sent == 0)
			retry++;

		if (sent)
			retry = 0;

		if (sent < 0 || retry > 5) {
			ok = false;
			break;
		}
	}

	return ok;
}

static void log_task(void *pvParameters)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	int srv_sock, client, opt = 1;
	struct log_msg msg;
	bool ok;

	g_queue = xQueueCreateStatic(QUEUE_LENGTH, sizeof(struct log_msg),
				     g_queue_storage, &g_static_queue);

	srv_sock = server_sock_init(2); // Initial server configuration.
	if (srv_sock < 0)
		vTaskDelete(NULL);

	for (;;) {
		client = accept(srv_sock, (struct sockaddr *)&addr, &len);
		if (client < 0)
			continue;

		// fcntl(new_client, F_SETFL, O_NONBLOCK);
		setsockopt(client, SOL_SOCKET, TCP_NODELAY, &opt, sizeof(int));

		while (client >= 0) {
			ok = xQueueReceive(g_queue, &msg, portMAX_DELAY) == pdPASS;
			if (!ok)
				continue;

			ok = client_sock_write(client, msg.buf, msg.len);
			if (ok)
				continue;

			shutdown(client, SHUT_RDWR);
			close(client);
			client = -1;
		}
	}
}

void log_send(const struct log_msg *msg)
{
	xQueueSend(g_queue, (void *)msg, (TickType_t)10);
}

void log_init(void)
{
	xTaskCreate(log_task, "log_task", 1024, NULL, 2, NULL);
}
