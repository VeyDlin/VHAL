#pragma once
#include "IAdapter.h"
#include "SocketAdapter.h"
#include <Adapter/Utilities/NetworkTypes.h>

#define VHAL_SOCKET_LISTENER_ADAPTER


// A TCP listening socket. It binds a port, listens, and hands out the connections that clients open. Each connection is a
// SocketAdapter from a pool that the listener owns, so accepting needs no heap.
//
// Like SocketAdapter, the class is not a template: an external module with its own TCP/IP stack implements the same
// interface. The link must be up before SetParameters(), which binds the port.
class SocketListenerAdapter : public IAdapter {
public:
	struct Parameters {
		// The port to bind. 0 asks the stack for a free port; GetLocalPort() reports which one it chose.
		uint16 port = 0;
		// The number of connections the stack may hold while none is accepted yet.
		uint8 backlog = 2;
	};


protected:
	Parameters parameters;
	uint32 acceptTimeout = 10000;


public:
	// Binds and listens with val. Closes the listener and every pooled connection first, as SocketAdapter closes its
	// connection.
	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	const Parameters& GetParameters() const {
		return parameters;
	}


	// Limit for one Accept(), in milliseconds. 0 makes Accept() non-blocking: it returns timeout at once when no
	// connection is pending. The value is applied at the next Accept().
	virtual void SetAcceptTimeout(uint32 val) {
		acceptTimeout = val;
	}


	// Returns an open connection from the pool. Its operations are those of a client SocketAdapter, and its Open()
	// returns invalidParameter, because it is already connected.
	// timeout: nothing is pending within the accept timeout.
	// busy: every pool slot is in use. The pending connection stays queued until a slot is free.
	// noConnection: the listener is closed (see Close()).
	// noInit: the listener is deinitialized.
	// A slot is free again once the caller closes its connection with Close(). The pointer stays valid for the life of
	// the listener, but after the slot is reused it refers to the new connection. Each connection starts with the default
	// Parameters and the I/O timeout SocketAdapter::DefaultIoTimeoutMs, also when its slot was used before. A change of
	// either is for that connection only.
	virtual Result<SocketAdapter*> Accept() = 0;


	// The port the listener is bound to. Useful after SetParameters() with port 0.
	virtual Result<uint16> GetLocalPort() = 0;


	// Stops listening. Connections already accepted stay open.
	virtual ResultStatus Close() = 0;


protected:
	virtual ResultStatus Initialization() = 0;
};
