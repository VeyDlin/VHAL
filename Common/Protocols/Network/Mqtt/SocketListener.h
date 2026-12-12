#pragma once
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Listener.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <type_traits>


namespace Mqtt {


// Mqtt::Listener over a SocketListenerAdapter: the TCP connections that clients open to the port the adapter is bound to. The
// application binds the port before the broker runs (SocketListenerAdapter::SetParameters()). This class does not bind, listen or
// close the port's connections, except through Close() of the listener.
//
// The template arguments:
//   ListenerAdapter   the listener adapter the application owns: SocketListenerAdapter, or a port's own class such as
//                     SocketListenerAdapterESP<N>.
//   Adapter           the type of the pooled connections, wrapped in each SocketTransport the listener returns. It is SocketAdapter
//                     for the base class, or the port's own connection type.
//
// REQUIREMENT: the listener's pool must hold objects of type Adapter. Accept() returns a SocketAdapter* from the pool, and this class
// converts it to Adapter& with static_cast, which is a downcast. The pool holds the port's connection type when the port declares one
// (SocketListenerAdapterESP<N> holds SocketAdapterESP), so SocketListener<SocketListenerAdapterESP<N>, SocketAdapterESP> is valid.
// Pairing a listener with an Adapter that the pool does not hold is undefined behaviour, and no check can catch it here: the adapter
// interface returns SocketAdapter* and does not name the pool's type. The static_assert below rules out types that are not sockets
// at all. static_cast is used instead of dynamic_cast, because VHAL builds without RTTI.
//
// Accept(timeoutMs) sets the adapter's accept timeout to timeoutMs, then calls Accept(), so each call has its own limit. The errors of
// the adapter are passed on as they are: timeout, busy, noConnection, noInit, readError.
//
// Freeing the slot: the connection that Accept() returns is a SocketTransport over the pooled connection. The broker calls the
// connection's Close(), which calls the pooled connection's Close(), and that frees the slot for the next Accept(). A broker that
// does not call Close() keeps the slot, so with every slot open Accept() returns busy.
//
// The class holds a reference to the adapter and no other state. Each member calls the adapter by name, so there is no virtual
// function of this class.
//
// Usage:
//
//   SocketListenerAdapterESP<4> adapter;
//   Mqtt::SocketListener<SocketListenerAdapterESP<4>, SocketAdapterESP> listener(adapter);
//   Result<Mqtt::SocketListener<SocketListenerAdapterESP<4>, SocketAdapterESP>::ConnectionType> accepted = listener.Accept(1000);
template <typename ListenerAdapter = SocketListenerAdapter, typename Adapter = SocketAdapter>
class SocketListener {
	static_assert(std::is_base_of_v<SocketListenerAdapter, ListenerAdapter>, "SocketListener needs a SocketListenerAdapter");
	static_assert(std::is_base_of_v<SocketAdapter, Adapter>, "SocketListener needs a SocketAdapter as its connection type");

public:
	using ConnectionType = SocketTransport<Adapter>;


private:
	ListenerAdapter& listener;


public:
	explicit SocketListener(ListenerAdapter& listenerAdapter) : listener(listenerAdapter) {
	}


	// Waits up to timeoutMs for a connection (0 never waits). Returns the connection as a SocketTransport, already open.
	Result<ConnectionType> Accept(uint32 timeoutMs) {
		listener.SetAcceptTimeout(timeoutMs);
		Result<SocketAdapter*> accepted = listener.Accept();
		if (accepted.IsErr()) {
			return accepted.Error();
		}

		// The pool holds Adapter objects; see the REQUIREMENT above.
		Adapter& connection = static_cast<Adapter&>(*accepted.Value());
		return ConnectionType(connection);
	}


	ResultStatus Close() {
		return listener.Close();
	}
};


static_assert(Listener<SocketListener<>>, "SocketListener<> must satisfy Mqtt::Listener");


}
