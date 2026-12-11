#pragma once
// Private to the host socket ports: only SocketAdapterHost.h, SocketListenerAdapterHost.h and DatagramAdapterHost.h include
// it. Every difference between Winsock2 (Windows, MinGW) and the POSIX sockets (Linux) is kept in this file, so the three
// ports read the same on both. Host only: this header is never built for a target.

#if defined(_WIN32)
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#include <winsock2.h>
	#include <ws2tcpip.h>
#else
	#include <arpa/inet.h>
	#include <cerrno>
	#include <fcntl.h>
	#include <netdb.h>
	#include <netinet/in.h>
	#include <netinet/tcp.h>
	#include <sys/select.h>
	#include <sys/socket.h>
	#include <sys/time.h>
	#include <sys/types.h>
	#include <unistd.h>
#endif

#include <Adapter/Utilities/NetworkTypes.h>
#include <System/System.h>
#include <cstring>


namespace SocketHostPlatform {


#if defined(_WIN32)
using Handle = SOCKET;
using AddressLength = int;
constexpr Handle InvalidHandle = INVALID_SOCKET;
#else
using Handle = int;
using AddressLength = socklen_t;
constexpr Handle InvalidHandle = -1;
#endif


// Winsock must start before its first socket call. The POSIX sockets need no start. The function-local static makes the
// start happen once, however many adapters are used.
inline bool Start() {
#if defined(_WIN32)
	static const bool started = []() -> bool {
		WSADATA data{};
		return WSAStartup(MAKEWORD(2, 2), &data) == 0;
	}();
	return started;
#else
	return true;
#endif
}


inline int LastError() {
#if defined(_WIN32)
	return WSAGetLastError();
#else
	return errno;
#endif
}


// A non-blocking call that has nothing to do yet.
inline bool IsWouldBlock(int error) {
#if defined(_WIN32)
	return error == WSAEWOULDBLOCK;
#else
	return error == EAGAIN || error == EWOULDBLOCK;
#endif
}


// A send that the send timeout (SO_SNDTIMEO) ended, or a send that would block. Winsock reports the expired timeout as WSAETIMEDOUT,
// and POSIX reports it as EAGAIN or EWOULDBLOCK, as it reports a non-blocking send that would block.
inline bool IsSendTimedOut(int error) {
#if defined(_WIN32)
	return error == WSAETIMEDOUT || error == WSAEWOULDBLOCK;
#else
	return error == EAGAIN || error == EWOULDBLOCK;
#endif
}


// A non-blocking connect that is still in progress. Winsock reports it as WSAEWOULDBLOCK, POSIX as EINPROGRESS.
inline bool IsConnectPending(int error) {
#if defined(_WIN32)
	return error == WSAEWOULDBLOCK;
#else
	return error == EINPROGRESS;
#endif
}


inline bool IsInterrupted(int error) {
#if defined(_WIN32)
	return error == WSAEINTR;
#else
	return error == EINTR;
#endif
}


inline Handle CreateStream() {
	return socket(AF_INET, SOCK_STREAM, 0);
}


inline Handle CreateDatagram() {
	return socket(AF_INET, SOCK_DGRAM, 0);
}


inline void CloseSocket(Handle handle) {
#if defined(_WIN32)
	closesocket(handle);
#else
	::close(handle);
#endif
}


inline bool IsValid(Handle handle) {
	return handle != InvalidHandle;
}


// Blocking mode on or off. The non-blocking mode is used for connect() and for a listener, which must not block.
inline bool SetBlocking(Handle handle, bool blocking) {
#if defined(_WIN32)
	u_long mode = blocking ? 0UL : 1UL;
	return ioctlsocket(handle, FIONBIO, &mode) == 0;
#else
	int flags = fcntl(handle, F_GETFL, 0);
	if (flags < 0) {
		return false;
	}

	flags = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
	return fcntl(handle, F_SETFL, flags) == 0;
#endif
}


inline timeval ToTimeval(uint32 milliseconds) {
	timeval value{};
	value.tv_sec = static_cast<decltype(timeval::tv_sec)>(milliseconds / 1000U);
	value.tv_usec = static_cast<decltype(timeval::tv_usec)>((milliseconds % 1000U) * 1000U);
	return value;
}


// Waits until the socket is readable, or writable when forWrite is set, or until the limit passes. A zero limit only polls.
// Returns the number of ready sockets: 1 when ready, 0 on timeout, -1 on error.
inline int WaitReady(Handle handle, uint32 milliseconds, bool forWrite) {
	fd_set set;
	FD_ZERO(&set);
	FD_SET(handle, &set);
	timeval limit = ToTimeval(milliseconds);
	fd_set *readSet = forWrite ? nullptr : &set;
	fd_set *writeSet = forWrite ? &set : nullptr;
#if defined(_WIN32)
	return select(0, readSet, writeSet, nullptr, &limit);
#else
	return select(static_cast<int>(handle) + 1, readSet, writeSet, nullptr, &limit);
#endif
}


// Sets a socket option, which is an int or a struct, as setsockopt() takes it.
inline bool SetOption(Handle handle, int level, int name, const void *value, uint32 length) {
#if defined(_WIN32)
	return setsockopt(handle, level, name, static_cast<const char *>(value), static_cast<int>(length)) == 0;
#else
	return setsockopt(handle, level, name, value, static_cast<socklen_t>(length)) == 0;
#endif
}


// The send limit of a blocking socket, in milliseconds. Winsock takes a DWORD in milliseconds, POSIX a timeval.
inline bool SetSendTimeout(Handle handle, uint32 milliseconds) {
#if defined(_WIN32)
	DWORD limit = static_cast<DWORD>(milliseconds);
	return SetOption(handle, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
#else
	timeval limit = ToTimeval(milliseconds);
	return SetOption(handle, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
#endif
}


// Returns the number of bytes sent, or -1 on error. MSG_NOSIGNAL keeps a closed peer from raising SIGPIPE, which would end
// a host program; Winsock does not raise that signal.
inline int Send(Handle handle, const uint8 *buffer, uint32 size) {
#if defined(_WIN32)
	return send(handle, reinterpret_cast<const char *>(buffer), static_cast<int>(size), 0);
#else
	return static_cast<int>(send(handle, buffer, size, MSG_NOSIGNAL));
#endif
}


// Returns the number of bytes received, 0 when the peer closed the connection, or -1 on error.
inline int Receive(Handle handle, uint8 *buffer, uint32 size) {
#if defined(_WIN32)
	return recv(handle, reinterpret_cast<char *>(buffer), static_cast<int>(size), 0);
#else
	return static_cast<int>(recv(handle, buffer, size, 0));
#endif
}


// Receives one datagram into buffer and writes the sender to from. Returns the bytes copied, or -1 on error. When the
// datagram is larger than the buffer, truncated is set and the copy is the buffer size; the rest of the datagram is dropped.
// POSIX reports the full length with MSG_TRUNC, Winsock fails with WSAEMSGSIZE after it has filled the buffer.
inline int ReceiveFrom(Handle handle, uint8 *buffer, uint32 size, sockaddr_in& from, bool& truncated) {
	truncated = false;
	AddressLength fromLength = sizeof(from);
#if defined(_WIN32)
	int received = recvfrom(handle, reinterpret_cast<char *>(buffer), static_cast<int>(size), 0,
		reinterpret_cast<sockaddr *>(&from), &fromLength);
	if (received < 0 && LastError() == WSAEMSGSIZE) {
		truncated = true;
		return static_cast<int>(size);
	}

	return received;
#else
	ssize_t received = recvfrom(handle, buffer, size, MSG_TRUNC, reinterpret_cast<sockaddr *>(&from), &fromLength);
	if (received > static_cast<ssize_t>(size)) {
		truncated = true;
		return static_cast<int>(size);
	}

	return static_cast<int>(received);
#endif
}


// Sends one datagram. Returns the bytes sent, or -1 on error.
inline int SendTo(Handle handle, const uint8 *buffer, uint32 size, const sockaddr_in& to) {
#if defined(_WIN32)
	return sendto(handle, reinterpret_cast<const char *>(buffer), static_cast<int>(size), 0,
		reinterpret_cast<const sockaddr *>(&to), static_cast<AddressLength>(sizeof(to)));
#else
	return static_cast<int>(sendto(handle, buffer, size, MSG_NOSIGNAL,
		reinterpret_cast<const sockaddr *>(&to), static_cast<AddressLength>(sizeof(to))));
#endif
}


// Lets a socket bind a port that a socket closed a moment ago still holds (TIME_WAIT), and lets the mDNS sockets share 5353.
// Winsock is left alone: there SO_REUSEADDR lets a second socket take a port that is in use, which a test must not get.
inline void SetReuseAddress(Handle handle) {
#if defined(_WIN32)
	(void)handle;
#else
	int one = 1;
	SetOption(handle, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
}


inline bool Bind(Handle handle, const sockaddr_in& address) {
	return bind(handle, reinterpret_cast<const sockaddr *>(&address), static_cast<AddressLength>(sizeof(address))) == 0;
}


inline bool Listen(Handle handle, int backlog) {
	return listen(handle, backlog) == 0;
}


// Starts a connect on a socket that is already non-blocking. The result is 0 when the connection is up, or the error.
inline int StartConnect(Handle handle, const sockaddr_in& peer) {
	if (connect(handle, reinterpret_cast<const sockaddr *>(&peer), static_cast<AddressLength>(sizeof(peer))) == 0) {
		return 0;
	}

	return LastError();
}


// The error that a finished non-blocking connect left on the socket: 0 when it succeeded.
inline int PendingError(Handle handle) {
	int error = 0;
	AddressLength length = sizeof(error);
	if (getsockopt(handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&error), &length) != 0) {
		return LastError();
	}

	return error;
}


inline Handle AcceptConnection(Handle listener, sockaddr_in& peer) {
	AddressLength length = sizeof(peer);
	return accept(listener, reinterpret_cast<sockaddr *>(&peer), &length);
}


inline bool GetSocketName(Handle handle, sockaddr_in& address) {
	AddressLength length = sizeof(address);
	return getsockname(handle, reinterpret_cast<sockaddr *>(&address), &length) == 0;
}


inline bool GetPeerName(Handle handle, sockaddr_in& address) {
	AddressLength length = sizeof(address);
	return getpeername(handle, reinterpret_cast<sockaddr *>(&address), &length) == 0;
}


// The bytes of sin_addr are the octets as written, in network order, so they copy straight to and from Ipv4Address.
inline sockaddr_in ToSockaddr(const Endpoint& endpoint) {
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_port = htons(endpoint.port);
	std::memcpy(&address.sin_addr, endpoint.address.bytes, Ipv4Address::size);
	return address;
}


inline Endpoint ToEndpoint(const sockaddr_in& address) {
	Endpoint endpoint;
	std::memcpy(endpoint.address.bytes, &address.sin_addr, Ipv4Address::size);
	endpoint.port = ntohs(address.sin_port);
	return endpoint;
}


}
