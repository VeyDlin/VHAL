#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <span>


namespace Mqtt {


// The byte streams that the MQTT client and broker run on. A transport is any type that satisfies one of the two concepts below.
// The check is at compile time: the client calls the type's members by name, with no virtual call. A type that misses an operation,
// or returns another type from it, does not satisfy the concept, and the error names the concept.
//
// Connection<T> is an open, ordered, lossless byte stream in both directions. Its members:
//   Write(bytes, timeoutMs)    sends all of bytes within timeoutMs, or returns an error: timeout when the limit passes. Returns
//                              ResultStatus. A transport that cannot bound a write documents what 0 does (SocketTransport: the
//                              adapter's write waits up to its connect timeout).
//   Read(buffer, timeoutMs)    receives 1 to buffer.size() bytes and returns their count. Returns 0 when nothing arrived within
//                              timeoutMs. A timeout of 0 never waits. A connection that the peer closed returns
//                              ResultStatus::noConnection. Returns Result<uint32>.
//   Close()                    closes the connection. Returns ResultStatus.
//   IsOpen() const             true while the connection is open. Returns bool.
//
// Transport<T> is a Connection that the client can open itself: Open(host, port) connects to the server at host and port and returns
// ResultStatus. The broker does not use Open(): it gets Connection objects from its listener.
//
// A user's transport is a class with these members, written the same way as the shipped SocketTransport:
//
//   class BridgeTransport {
//   public:
//       ResultStatus Open(const char* host, uint16 port) { ... }
//       ResultStatus Close() { ... }
//       bool IsOpen() const { ... }
//       ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) { ... }
//       Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) { ... }
//   };
//
//   static_assert(Mqtt::Transport<BridgeTransport>);
//
// The members are not virtual, so the type is used as a template argument and no base class is needed.
template <typename T>
concept Connection = requires(T& connection, const T& view, std::span<const uint8> outgoing, std::span<uint8> incoming, uint32 timeoutMs) {
	{ connection.Write(outgoing, timeoutMs) } -> std::same_as<ResultStatus>;
	{ connection.Read(incoming, timeoutMs) } -> std::same_as<Result<uint32>>;
	{ connection.Close() } -> std::same_as<ResultStatus>;
	{ view.IsOpen() } -> std::same_as<bool>;
};


// A Connection that the client can open: Open(host, port) connects, and returns ResultStatus.
template <typename T>
concept Transport = Connection<T> && requires(T& transport, const char* host, uint16 port) {
	{ transport.Open(host, port) } -> std::same_as<ResultStatus>;
};


}
