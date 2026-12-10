#pragma once
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Port/ESP32/Common/SocketAdapterESP.h>
#include <array>
#include <cerrno>
#include <cstring>


// A TCP listening socket on the ESP-IDF lwIP stack. The stack must be started, as for SocketAdapterESP: the Wi-Fi
// adapter's SetParameters() does that.
//
// The pool holds MaxConnections SocketAdapterESP objects. Accept() takes a free one with lwip_accept(); a slot is free
// again after the caller closes its connection. lwIP queues a pending connection in its own backlog, so with every slot in
// use Accept() returns busy and leaves the connection in that queue.
//
// The lwip_* names are used on purpose, as in SocketAdapterESP.h.
template <uint8 MaxConnections>
class SocketListenerAdapterESP : public SocketListenerAdapter {
	static_assert(MaxConnections >= 1, "SocketListenerAdapterESP needs at least one connection slot");


private:
	std::array<SocketAdapterESP, MaxConnections> connections;
	int listenerHandle = -1;


public:
	SocketListenerAdapterESP() = default;

	SocketListenerAdapterESP(const SocketListenerAdapterESP&) = delete;
	SocketListenerAdapterESP& operator=(const SocketListenerAdapterESP&) = delete;

	// A listener that was never set up through SetParameters() can still be listening, so it is closed here too.
	~SocketListenerAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		} else {
			Close();
		}
	}


	// Closes the listener and every pooled connection. The lwIP stack and the link stay up: they are not this adapter's.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		for (SocketAdapterESP& connection : connections) {
			connection.Deinitialization();
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	Result<SocketAdapter *> Accept() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsListening()) {
			return ResultStatus::noConnection;
		}

		// The slot is checked before lwip_accept(), so a full pool leaves the pending connection in the backlog.
		SocketAdapterESP *slot = FindFreeSlot();
		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		// lwip_select() with a zero limit only polls, which is the accept timeout of 0.
		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(listenerHandle, &readSet);
		timeval limit = SocketAdapterESP::MakeTimeval(acceptTimeout);
		int ready = lwip_select(listenerHandle + 1, &readSet, nullptr, nullptr, &limit);
		if (ready == 0) {
			return ResultStatus::timeout;
		}

		if (ready < 0) {
			return ResultStatus::readError;
		}

		int handle = lwip_accept(listenerHandle, nullptr, nullptr);
		if (handle < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				return ResultStatus::timeout;
			}

			return ResultStatus::noConnection;
		}

		slot->Adopt(handle);
		SocketAdapter *connection = slot;
		return connection;
	}


	Result<uint16> GetLocalPort() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsListening()) {
			return ResultStatus::noConnection;
		}

		sockaddr_in address = {};
		socklen_t length = sizeof(address);
		if (lwip_getsockname(listenerHandle, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
			return ResultStatus::noConnection;
		}

		return static_cast<uint16>(ntohs(address.sin_port));
	}


	// Stops listening. The accepted connections stay open.
	ResultStatus Close() override {
		if (listenerHandle >= 0) {
			lwip_close(listenerHandle);
			listenerHandle = -1;
		}

		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Any lwIP call before the stack is started resets the chip, so the check comes first, as in SocketAdapterESP.
		if (!LwipStackStarted()) {
			return ResultStatus::noInit;
		}

		// A new binding starts from nothing, as SocketAdapter's SetParameters() closes its connection.
		Close();
		for (SocketAdapterESP& connection : connections) {
			connection.Close();
		}

		int handle = lwip_socket(AF_INET, SOCK_STREAM, 0);
		if (handle < 0) {
			return ResultStatus::noConnection;
		}

		int one = 1;
		lwip_setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

		// The wildcard address listens on every interface of the device.
		sockaddr_in address = {};
		address.sin_family = AF_INET;
		address.sin_port = htons(parameters.port);
		address.sin_addr.s_addr = htonl(INADDR_ANY);

		int flags = lwip_fcntl(handle, F_GETFL, 0);
		if (lwip_bind(handle, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0
			|| lwip_listen(handle, parameters.backlog) != 0
			|| flags < 0 || lwip_fcntl(handle, F_SETFL, flags | O_NONBLOCK) < 0) {
			lwip_close(handle);
			return ResultStatus::noConnection;
		}

		listenerHandle = handle;
		return AfterInitialization();
	}


private:
	bool IsListening() const {
		return listenerHandle >= 0;
	}


	SocketAdapterESP *FindFreeSlot() {
		for (SocketAdapterESP& connection : connections) {
			if (!connection.IsOpen()) {
				return &connection;
			}
		}

		return nullptr;
	}
};
