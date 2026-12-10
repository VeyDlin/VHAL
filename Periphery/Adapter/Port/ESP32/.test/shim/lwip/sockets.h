#pragma once
// Desktop stand-in for ESP-IDF's lwIP socket API (components/lwip/lwip/src/include/lwip/sockets.h, v5.5.2): the lwip_* calls,
// the option and flag names and the address types that the socket adapter uses. Each call appends its name and descriptor to
// socketCallLog. Descriptors that are open are kept in socketStubRegistry, so a test can see a socket that was never closed.
// lwip_getaddrinfo() allocates its result, which lwip_freeaddrinfo() frees; addrinfoLiveCount counts what is still held.
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <set>
#include <string>
#include <sys/time.h>
#include <sys/types.h>
#include <vector>

#if __has_include(<sys/select.h>)
	#include <sys/select.h>
#else
	// The desktop C library of the host has no sys/select.h, so the descriptor set is declared here.
	#define FD_SETSIZE 64

	struct fd_set {
		uint32_t fds_bits[FD_SETSIZE / 32];
	};

	#define FD_ZERO(set) std::memset((set), 0, sizeof(fd_set))
	#define FD_SET(descriptor, set) ((set)->fds_bits[0] |= (1U << (descriptor)))
#endif


#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 0xfff
#define SO_ERROR 0x1007
#define SO_RCVTIMEO 0x1006
#define SO_SNDTIMEO 0x1005
#define MSG_DONTWAIT 0x08
#define MSG_TRUNC 0x04
#define F_GETFL 3
#define F_SETFL 4
#define O_NONBLOCK 1
#define SO_REUSEADDR 0x0004
#define SO_BROADCAST 0x0020
#define IPPROTO_IP 0
#define IP_ADD_MEMBERSHIP 3
#define IP_DROP_MEMBERSHIP 4
#define INADDR_ANY 0U


typedef uint32_t socklen_t;
typedef long suseconds_t;


struct in_addr {
	uint32_t s_addr;
};


struct iovec {
	void *iov_base;
	size_t iov_len;
};


struct msghdr {
	void *msg_name;
	socklen_t msg_namelen;
	struct iovec *msg_iov;
	int msg_iovlen;
	void *msg_control;
	socklen_t msg_controllen;
	int msg_flags;
};


struct ip_mreq {
	struct in_addr imr_multiaddr;
	struct in_addr imr_interface;
};


// The host is little-endian, as the ESP32 and the test PCs are, so the network order swaps the bytes.
inline uint16_t htons(uint16_t value) {
	return static_cast<uint16_t>((value << 8) | (value >> 8));
}


inline uint16_t ntohs(uint16_t value) {
	return htons(value);
}


inline uint32_t htonl(uint32_t value) {
	return __builtin_bswap32(value);
}


inline uint32_t ntohl(uint32_t value) {
	return htonl(value);
}


struct sockaddr {
	uint8_t sa_len;
	uint8_t sa_family;
	char sa_data[14];
};


struct sockaddr_in {
	uint8_t sin_len;
	uint8_t sin_family;
	uint16_t sin_port;
	struct in_addr sin_addr;
	char sin_zero[8];
};


struct addrinfo {
	int ai_flags;
	int ai_family;
	int ai_socktype;
	int ai_protocol;
	socklen_t ai_addrlen;
	struct sockaddr *ai_addr;
	char *ai_canonname;
	struct addrinfo *ai_next;
};


struct SocketStubRegistry {
	std::set<int> openDescriptors;
	int nextDescriptor = 3;
	// The address that lwip_getaddrinfo() returns, in network byte order: 192.168.1.10.
	uint8_t resolvedOctets[4] = { 192, 168, 1, 10 };
	bool stackStarted = true;
};


inline SocketStubRegistry socketStubRegistry;
inline std::vector<std::string> socketCallLog;
inline int addrinfoLiveCount = 0;
// Descriptors that lwip_accept() hands out next, in order. A test pushes one for each connection that clients have opened.
inline std::vector<int> socketStubPendingAccepts;


inline void SocketStubLog(const std::string& entry) {
	socketCallLog.push_back(entry);
}


// Opens a descriptor in the registry; esp-tls uses it too for the socket under a TLS connection.
inline int SocketStubOpen() {
	int descriptor = socketStubRegistry.nextDescriptor;
	socketStubRegistry.nextDescriptor++;
	socketStubRegistry.openDescriptors.insert(descriptor);
	return descriptor;
}


inline void SocketStubClose(int descriptor) {
	socketStubRegistry.openDescriptors.erase(descriptor);
}


inline bool SocketStubIsOpen(int descriptor) {
	return socketStubRegistry.openDescriptors.count(descriptor) != 0;
}


inline int lwip_socket(int domain, int type, int protocol) {
	(void)domain;
	(void)type;
	(void)protocol;
	int descriptor = SocketStubOpen();
	SocketStubLog("lwip_socket:" + std::to_string(descriptor));
	return descriptor;
}


// Closing a descriptor that is not open fails with EBADF, as lwIP does.
inline int lwip_close(int s) {
	SocketStubLog("lwip_close:" + std::to_string(s));
	if (!SocketStubIsOpen(s)) {
		errno = EBADF;
		return -1;
	}

	SocketStubClose(s);
	return 0;
}


inline int lwip_connect(int s, const struct sockaddr *name, socklen_t namelen) {
	(void)name;
	(void)namelen;
	SocketStubLog("lwip_connect:" + std::to_string(s));
	return SocketStubIsOpen(s) ? 0 : -1;
}


inline ssize_t lwip_send(int s, const void *dataptr, size_t size, int flags) {
	(void)dataptr;
	(void)flags;
	SocketStubLog("lwip_send:" + std::to_string(s));
	return SocketStubIsOpen(s) ? static_cast<ssize_t>(size) : -1;
}


inline ssize_t lwip_recv(int s, void *mem, size_t len, int flags) {
	(void)mem;
	(void)len;
	(void)flags;
	SocketStubLog("lwip_recv:" + std::to_string(s));
	return SocketStubIsOpen(s) ? 0 : -1;
}


inline int lwip_setsockopt(int s, int level, int optname, const void *optval, socklen_t optlen) {
	(void)level;
	(void)optval;
	(void)optlen;
	SocketStubLog("lwip_setsockopt:" + std::to_string(s) + ":" + std::to_string(optname));
	return SocketStubIsOpen(s) ? 0 : -1;
}


inline int lwip_getsockopt(int s, int level, int optname, void *optval, socklen_t *optlen) {
	(void)level;
	(void)optlen;
	SocketStubLog("lwip_getsockopt:" + std::to_string(s) + ":" + std::to_string(optname));
	if (optname == SO_ERROR && optval != nullptr) {
		*static_cast<int *>(optval) = 0;
	}
	return SocketStubIsOpen(s) ? 0 : -1;
}


inline int lwip_fcntl(int s, int cmd, int val) {
	(void)val;
	SocketStubLog("lwip_fcntl:" + std::to_string(s) + ":" + std::to_string(cmd));
	return 0;
}


inline int lwip_select(int maxfdp1, fd_set *readset, fd_set *writeset, fd_set *exceptset, struct timeval *timeout) {
	(void)maxfdp1;
	(void)readset;
	(void)writeset;
	(void)exceptset;
	(void)timeout;
	SocketStubLog("lwip_select");
	return 1;
}


inline int lwip_getaddrinfo(const char *nodename, const char *servname, const struct addrinfo *hints, struct addrinfo **res) {
	(void)servname;
	(void)hints;
	SocketStubLog(std::string("lwip_getaddrinfo:") + (nodename != nullptr ? nodename : ""));
	struct addrinfo *info = new addrinfo();
	struct sockaddr_in *address = new sockaddr_in();
	address->sin_family = AF_INET;
	std::memcpy(&address->sin_addr, socketStubRegistry.resolvedOctets, sizeof(address->sin_addr));
	info->ai_family = AF_INET;
	info->ai_socktype = SOCK_STREAM;
	info->ai_addrlen = sizeof(*address);
	info->ai_addr = reinterpret_cast<struct sockaddr *>(address);
	addrinfoLiveCount++;
	*res = info;
	return 0;
}


inline void lwip_freeaddrinfo(struct addrinfo *ai) {
	SocketStubLog("lwip_freeaddrinfo");
	addrinfoLiveCount--;
	delete reinterpret_cast<struct sockaddr_in *>(ai->ai_addr);
	delete ai;
}


inline int lwip_bind(int s, const struct sockaddr *name, socklen_t namelen) {
	(void)name;
	(void)namelen;
	SocketStubLog("lwip_bind:" + std::to_string(s));
	return SocketStubIsOpen(s) ? 0 : -1;
}


inline int lwip_listen(int s, int backlog) {
	(void)backlog;
	SocketStubLog("lwip_listen:" + std::to_string(s));
	return SocketStubIsOpen(s) ? 0 : -1;
}


// Hands out the next pending descriptor. With none pending it fails with EWOULDBLOCK, which the adapters report as timeout.
inline int lwip_accept(int s, struct sockaddr *addr, socklen_t *addrlen) {
	(void)addr;
	(void)addrlen;
	SocketStubLog("lwip_accept:" + std::to_string(s));
	if (!SocketStubIsOpen(s)) {
		errno = EBADF;
		return -1;
	}

	if (socketStubPendingAccepts.empty()) {
		errno = EWOULDBLOCK;
		return -1;
	}

	int descriptor = socketStubPendingAccepts.front();
	socketStubPendingAccepts.erase(socketStubPendingAccepts.begin());
	return descriptor;
}


inline int lwip_getsockname(int s, struct sockaddr *name, socklen_t *namelen) {
	(void)namelen;
	SocketStubLog("lwip_getsockname:" + std::to_string(s));
	if (!SocketStubIsOpen(s)) {
		return -1;
	}

	struct sockaddr_in *address = reinterpret_cast<struct sockaddr_in *>(name);
	address->sin_family = AF_INET;
	address->sin_port = htons(49152);
	return 0;
}


inline int lwip_getpeername(int s, struct sockaddr *name, socklen_t *namelen) {
	(void)namelen;
	SocketStubLog("lwip_getpeername:" + std::to_string(s));
	if (!SocketStubIsOpen(s)) {
		return -1;
	}

	struct sockaddr_in *address = reinterpret_cast<struct sockaddr_in *>(name);
	address->sin_family = AF_INET;
	address->sin_port = htons(80);
	std::memcpy(&address->sin_addr, socketStubRegistry.resolvedOctets, sizeof(address->sin_addr));
	return 0;
}


inline ssize_t lwip_sendto(int s, const void *data, size_t size, int flags, const struct sockaddr *to, socklen_t tolen) {
	(void)data;
	(void)flags;
	(void)to;
	(void)tolen;
	SocketStubLog("lwip_sendto:" + std::to_string(s));
	return SocketStubIsOpen(s) ? static_cast<ssize_t>(size) : -1;
}


// The shim has no datagrams queued, so a receive finds nothing and fails with EWOULDBLOCK, which the adapter reports as timeout.
inline ssize_t lwip_recvmsg(int s, struct msghdr *message, int flags) {
	(void)message;
	(void)flags;
	SocketStubLog("lwip_recvmsg:" + std::to_string(s));
	if (!SocketStubIsOpen(s)) {
		errno = EBADF;
		return -1;
	}

	errno = EWOULDBLOCK;
	return -1;
}
