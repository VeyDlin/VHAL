#pragma once
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>


namespace Mqtt {


// The source of the connections that the MQTT broker serves. A listener is any type that satisfies the concept below. The check is
// at compile time: the broker calls the type's members by name, with no virtual call. A type that misses a member, or returns another
// type from one, does not satisfy the concept.
//
// Listener<L> has one type and three members:
//   ConnectionType             the type of the connections that Accept() returns. It must satisfy Connection (see Transport.h).
//   Accept(timeoutMs)          returns an open connection, or an error. Returns Result<ConnectionType>:
//                                ok:              a connection that is already open. The broker serves it, then calls its Close().
//                                timeout:         no connection arrived within timeoutMs. A timeoutMs of 0 never waits.
//                                busy:            every connection slot is in use. The pending connection waits until a slot is free.
//                                noConnection:    the listener is closed.
//                                Any other error is passed on to the caller as it is.
//   Close()                    stops listening. Connections already accepted stay open. Returns ResultStatus.
//
// Who frees a connection's slot is the listener's business: the broker calls Close() on each connection it is done with, and the
// listener is responsible for making that free the slot. SocketListener shows how: its connections are pooled SocketAdapters, and
// their Close() frees the pool slot.
//
// A user's listener is a class with these members, written the same way as the shipped SocketListener:
//
//   class BridgeListener {
//   public:
//       using ConnectionType = BridgeTransport;
//
//       Result<BridgeTransport> Accept(uint32 timeoutMs) { ... }
//       ResultStatus Close() { ... }
//   };
//
//   static_assert(Mqtt::Listener<BridgeListener>);
//
// The members are not virtual, so the type is used as a template argument and no base class is needed.
template <typename L>
concept Listener = requires {
	typename L::ConnectionType;
} && Connection<typename L::ConnectionType> && requires(L& listener, uint32 timeoutMs) {
	{ listener.Accept(timeoutMs) } -> std::same_as<Result<typename L::ConnectionType>>;
	{ listener.Close() } -> std::same_as<ResultStatus>;
};


}
