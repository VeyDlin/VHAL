#pragma once
// Desktop stand-in for ESP-IDF's esp-tls/esp_tls.h (v5.5.2): the configuration and the connection calls that the socket adapter
// uses. esp_tls_init() allocates the connection and esp_tls_conn_destroy() closes its socket and frees it, as the IDF does;
// espTlsLiveCount counts the connections not yet destroyed. Each call appends to socketCallLog.
#include "esp_err.h"
#include <lwip/sockets.h>
#include <cstddef>


#define ESP_TLS_ERR_SSL_WANT_READ -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880


struct esp_tls {
	int sockfd;
};


typedef struct esp_tls esp_tls_t;


struct esp_tls_cfg {
	const unsigned char *cacert_buf;
	unsigned int cacert_bytes;
	int timeout_ms;
	esp_err_t (*crt_bundle_attach)(void *conf);
};


typedef struct esp_tls_cfg esp_tls_cfg_t;


inline int espTlsLiveCount = 0;


inline esp_tls_t *esp_tls_init(void) {
	esp_tls_t *tls = new esp_tls();
	tls->sockfd = -1;
	espTlsLiveCount++;
	SocketStubLog("esp_tls_init");
	return tls;
}


inline int esp_tls_conn_new_sync(const char *hostname, int hostlen, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls) {
	(void)port;
	(void)cfg;
	SocketStubLog("esp_tls_conn_new_sync:" + std::string(hostname, static_cast<std::size_t>(hostlen)));
	tls->sockfd = SocketStubOpen();
	return 1;
}


inline esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *tls, int *sockfd) {
	*sockfd = tls->sockfd;
	return ESP_OK;
}


// Closes the socket under the connection and frees the connection, as esp-tls does.
inline int esp_tls_conn_destroy(esp_tls_t *tls) {
	SocketStubLog("esp_tls_conn_destroy:" + std::to_string(tls->sockfd));
	SocketStubClose(tls->sockfd);
	delete tls;
	espTlsLiveCount--;
	return 0;
}


inline ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t datalen) {
	(void)data;
	SocketStubLog("esp_tls_conn_write:" + std::to_string(tls->sockfd));
	return static_cast<ssize_t>(datalen);
}


inline ssize_t esp_tls_conn_read(esp_tls_t *tls, void *data, size_t datalen) {
	(void)data;
	(void)datalen;
	SocketStubLog("esp_tls_conn_read:" + std::to_string(tls->sockfd));
	return 0;
}
