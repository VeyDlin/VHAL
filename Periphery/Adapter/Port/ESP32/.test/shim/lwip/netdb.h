#pragma once
// Desktop stand-in for ESP-IDF's lwip/netdb.h: lwip_getaddrinfo() and lwip_freeaddrinfo() are declared with the addrinfo
// type in lwip/sockets.h, which holds the whole stub.
#include <lwip/sockets.h>
