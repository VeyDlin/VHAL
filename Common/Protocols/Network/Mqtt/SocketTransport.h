#pragma once
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace Mqtt {


// Mqtt::Transport over a SocketAdapter: TCP, or TLS over TCP, as the adapter's Parameters::protocol selects. The application sets the
// adapter's Parameters (protocol, CA certificate, connect timeout) before Open(). This class does not read or change them.
//
// The class holds a reference to the adapter and no other state. Each member calls the adapter by name, so there is no virtual
// function of this class. With the base SocketAdapter, the calls go through the adapter's virtual functions. Passing a port's own type
// as Adapter (for example SocketAdapterESP) names the target of each call at compile time, and the compiler can then inline the
// port's code when it can see the object's type.
//
// Write(bytes, timeoutMs) and Read(buffer, timeoutMs) each set the adapter's I/O limit to their timeoutMs, then make one call, as
// WebSocketConnection does. The limit is set on each call without a check of the last value, so it costs one call per operation.
// A Read() with 0 does not wait. A Write() with 0 has no non-blocking form in the adapter: it waits up to
// Parameters::connectTimeoutMs, as SocketAdapter::SetIoTimeout() explains, and this transport passes that on.
//
// The adapter's results map to the Connection contract this way:
//   timeout          -> Ok(0): nothing arrived within the timeout
//   connectionClosed -> noConnection: the peer closed the connection
//   any other error  -> returned as it is
template <typename Adapter = SocketAdapter>
class SocketTransport {
private:
	static constexpr std::size_t kMaxSize = 0xFFFFFFFFU;

	Adapter& adapter;


public:
	explicit SocketTransport(Adapter& adapterRef) : adapter(adapterRef) {
	}


	ResultStatus Open(const char* host, uint16 port) {
		return adapter.Open(host, port);
	}


	ResultStatus Close() {
		return adapter.Close();
	}


	bool IsOpen() const {
		return adapter.IsOpen();
	}


	// Sends all of bytes within timeoutMs or returns the adapter's error. Bytes larger than the adapter's 32-bit size limit are
	// refused, not cut short.
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		adapter.SetIoTimeout(timeoutMs);
		if (bytes.empty()) {
			return ResultStatus::ok;
		}

		if (bytes.size() > kMaxSize) {
			return ResultStatus::invalidParameter;
		}

		return adapter.WriteByteArray(bytes.data(), static_cast<uint32>(bytes.size()));
	}


	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		adapter.SetIoTimeout(timeoutMs);

		std::size_t size = buffer.size() < kMaxSize ? buffer.size() : kMaxSize;
		Result<uint32> result = adapter.ReadByteArray(buffer.data(), static_cast<uint32>(size));
		if (result.IsOk()) {
			return result.Value();
		}

		if (result.Error() == ResultStatus::timeout) {
			return static_cast<uint32>(0);
		}

		if (result.Error() == ResultStatus::connectionClosed) {
			return ResultStatus::noConnection;
		}

		return result.Error();
	}
};


static_assert(Transport<SocketTransport<SocketAdapter>>, "SocketTransport<SocketAdapter> must satisfy Mqtt::Transport");


}
