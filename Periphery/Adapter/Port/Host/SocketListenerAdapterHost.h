#pragma once
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Port/Host/SocketAdapterHost.h>
#include <Adapter/Port/Host/SocketHostPlatform.h>
#include <Utilities/Result/Result.h>
#include <array>

// HOST ONLY. This header is never built for a target. It is a SocketListenerAdapter over the PC's sockets, for the
// host tests of the servers: a server runs as a PC program, and the tests connect to it on 127.0.0.1.
//
// The pool holds MaxConnections SocketAdapterHost objects. Accept() hands out a free one; a slot is free again after the
// caller closes its connection.
template <uint8 MaxConnections>
class SocketListenerAdapterHost : public SocketListenerAdapter {
	static_assert(MaxConnections >= 1, "SocketListenerAdapterHost needs at least one connection slot");


private:
	std::array<SocketAdapterHost, MaxConnections> connections;
	SocketHostPlatform::Handle listener = SocketHostPlatform::InvalidHandle;


public:
	SocketListenerAdapterHost() = default;

	SocketListenerAdapterHost(const SocketListenerAdapterHost&) = delete;
	SocketListenerAdapterHost& operator=(const SocketListenerAdapterHost&) = delete;

	// A listener that was never set up through SetParameters() can still be listening, so it is closed here too.
	~SocketListenerAdapterHost() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		} else {
			Close();
		}
	}


	// Closes the listener and every pooled connection, then marks the adapter deinitialized.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		for (SocketAdapterHost& connection : connections) {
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

		// The slot is checked before the accept, so with every slot in use the pending connection stays in the queue.
		SocketAdapterHost *slot = FindFreeSlot();
		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		int ready = SocketHostPlatform::WaitReady(listener, acceptTimeout, false);
		if (ready == 0) {
			return ResultStatus::timeout;
		}

		if (ready < 0) {
			return ResultStatus::readError;
		}

		sockaddr_in peer{};
		SocketHostPlatform::Handle handle = SocketHostPlatform::AcceptConnection(listener, peer);
		if (!SocketHostPlatform::IsValid(handle)) {
			if (SocketHostPlatform::IsWouldBlock(SocketHostPlatform::LastError())) {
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

		sockaddr_in address{};
		if (!SocketHostPlatform::GetSocketName(listener, address)) {
			return ResultStatus::noConnection;
		}

		return SocketHostPlatform::ToEndpoint(address).port;
	}


	// Stops listening. The accepted connections stay open.
	ResultStatus Close() override {
		if (SocketHostPlatform::IsValid(listener)) {
			SocketHostPlatform::CloseSocket(listener);
			listener = SocketHostPlatform::InvalidHandle;
		}

		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// A new binding starts from nothing, as SocketAdapter's SetParameters() closes its connection.
		Close();
		for (SocketAdapterHost& connection : connections) {
			connection.Close();
		}

		if (!SocketHostPlatform::Start()) {
			return ResultStatus::noConnection;
		}

		SocketHostPlatform::Handle handle = SocketHostPlatform::CreateStream();
		if (!SocketHostPlatform::IsValid(handle)) {
			return ResultStatus::noConnection;
		}

		// The wildcard address 0.0.0.0 listens on every interface of the PC.
		sockaddr_in address = SocketHostPlatform::ToSockaddr(Endpoint{ Ipv4Address(), parameters.port });
		SocketHostPlatform::SetReuseAddress(handle);
		if (!SocketHostPlatform::Bind(handle, address) || !SocketHostPlatform::Listen(handle, parameters.backlog)
			|| !SocketHostPlatform::SetBlocking(handle, false)) {
			SocketHostPlatform::CloseSocket(handle);
			return ResultStatus::noConnection;
		}

		listener = handle;
		return AfterInitialization();
	}


private:
	bool IsListening() const {
		return SocketHostPlatform::IsValid(listener);
	}


	SocketAdapterHost *FindFreeSlot() {
		for (SocketAdapterHost& connection : connections) {
			if (!connection.IsOpen()) {
				return &connection;
			}
		}

		return nullptr;
	}
};
