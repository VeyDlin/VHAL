#pragma once
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Protocols/Network/WebSocket/WebSocketClient.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>


namespace Mqtt {


// MQTT 3.1.1 chapter 6: MQTT Control Packets carried in WebSocket binary data frames (RFC 6455). The transport is a Transport over
// WebSocketClient, so Mqtt::Client runs over it unchanged. The shape is that of SocketTransport: the template argument names the
// adapter, and the class holds references and fixed buffers, with no heap of its own. The allocator that WebSocketClient uses for
// reassembly is the caller's, and it is passed to the constructor.
//
// The path and the scheme. Mqtt::Client calls only Open(host, port), so the path and the ws or wss scheme cannot come from Open's
// arguments. The constructor takes them: pathText (default "/mqtt") and useTls (wss:// and the adapter's TLS). Open builds
// "ws://host:port/path", or "wss://", into a fixed buffer and connects. The URI has no effect on the MQTT protocol (chapter 6), so
// the choice belongs to the transport.
//
// The subprotocol. The client offers "mqtt" only. After the handshake the server must have selected "mqtt" (MQTT-6.0.0-4). A server
// that selected another name, or none, gets its connection closed with 1002, and Open returns protocolError.
//
// Write. Write(bytes, timeoutMs) sends bytes as one binary message (MQTT-6.0.0-1). The MQTT client writes a large PUBLISH in two
// calls, the head and then the payload, so that is two binary messages. Frames need not match packets (MQTT-6.0.0-2), so this is
// allowed. WebSocketClient has no write timeout of its own: the write waits on the adapter's I/O timeout, which Write sets to
// timeoutMs first. A timeoutMs of 0 is passed on as the adapter does with 0, which is to wait up to its connect timeout, as
// SocketTransport does. A failed or timed-out write has closed the connection (WebSocketClient does that), so IsOpen() is false.
//
// Read. Read(buffer, timeoutMs) returns the bytes of the received binary messages as one stream. WebSocketClient delivers a message
// through a callback inside Poll(), so Read calls Poll(timeoutMs) only when its own receive buffer is empty, and the messages that
// one Poll delivers are copied into that buffer. Read then hands them out in pieces. A message larger than the caller's buffer waits
// in the receive buffer for the next Reads, and several messages queue up to ReceiveBufferSize bytes. The stream does not follow the
// message boundaries, since MQTT packets need not match them (MQTT-6.0.0-2).
//
// The receive buffer is full. Between Polls, the socket is not read while bytes are buffered, so a slow reader holds back the peer
// through TCP. Within one Poll, WebSocketClient delivers every message that arrived during the poll's time, and its callback cannot
// stop the delivery. When a message does not fit in the free part of the buffer, the transport drops it and closes the connection
// with 1009. Read returns bufferOverflow after the bytes that were buffered before it. The MQTT client treats that as a lost
// connection, and it reconnects. A message larger than ReceiveBufferSize never fits, so the client's maxMessageSize is set to
// ReceiveBufferSize, and the client closes with 1009 at once, with messageTooLong.
//
// Text. A text message is a protocol violation (MQTT-6.0.0-1). The transport closes the connection with 1003 and Read returns
// protocolError after the bytes buffered before the text message.
//
// Peer close and timeout. A close by the peer returns noConnection after the bytes buffered before it. A Read with nothing to deliver
// within timeoutMs returns 0.
//
// Close. Close() runs the WebSocket close handshake. WebSocketClient waits up to its closeTimeoutMs (5000 ms by default) for the peer's
// close frame, so Close() can take longer than a Read's timeout. The socket is closed in every case.
//
// Not copyable or movable: the callbacks of the client refer to this object.
template <typename Adapter = SocketAdapter, size_t ReceiveBufferSize = 1024>
class WebSocketTransport {
private:
	static_assert(ReceiveBufferSize > 0, "WebSocketTransport: ReceiveBufferSize must be above 0");
	static_assert(ReceiveBufferSize <= 0xFFFFFFFFU, "WebSocketTransport: ReceiveBufferSize must fit in 32 bits");

	static constexpr size_t kMaxHostLength = 127;
	static constexpr size_t kMaxPathLength = 255;
	static constexpr size_t kUrlBufferSize = 6 + kMaxHostLength + 1 + 5 + kMaxPathLength + 1;
	static constexpr uint16 kCloseNormal = 1000;
	static constexpr uint16 kCloseProtocolError = 1002;
	static constexpr uint16 kCloseUnsupportedData = 1003;
	static constexpr uint16 kCloseMessageTooBig = 1009;
	static constexpr std::array<std::string_view, 1> kSubprotocols = { std::string_view("mqtt") };

	Adapter& adapter;
	WebSocketClient client;
	Callback::Function<uint32()> randomSource;
	Callback::Function<uint32()> clockMs;

	std::array<char, kMaxPathLength> path{};
	size_t pathLength = 0;
	bool pathFits = true;
	bool secure = false;
	std::array<char, kUrlBufferSize> url{};

	std::array<uint8, ReceiveBufferSize> receiveBuffer{};
	size_t receiveReadPosition = 0;
	size_t receiveLength = 0;
	// Set by a callback or by the Poll that failed. Read returns it after the buffered bytes, and it stays set until Open or Close.
	ResultStatus failure = ResultStatus::ok;
	// The close code that ends the connection when failure is set while the connection is still open.
	uint16 failureCloseCode = kCloseNormal;


public:
	// pathText is the URI path, for example "/mqtt". It is copied, so the caller's string need not stay alive. A path that does not
	// start with '/' or is longer than 255 bytes makes Open return invalidParameter. randomSource and clockSource are the two
	// WebSocketClient needs (see WebSocketClient::ConnectOptions). The allocator holds reassembled messages.
	WebSocketTransport(
		Adapter& adapterRef,
		Memory::IAllocator& memoryRef,
		Callback::Function<uint32()> randomSourceFunction,
		Callback::Function<uint32()> clockSource,
		std::string_view pathText = "/mqtt",
		bool useTls = false)
		: adapter(adapterRef)
		, client(adapterRef, memoryRef)
		, randomSource(randomSourceFunction)
		, clockMs(clockSource) {
		pathFits = pathText.size() <= kMaxPathLength;
		pathLength = pathFits ? pathText.size() : static_cast<size_t>(0);
		if (pathLength > 0) {
			std::memcpy(path.data(), pathText.data(), pathLength);
		}

		secure = useTls;

		client.onText = [this](std::string_view) {
			RefuseText();
		};
		client.onBinary = [this](std::span<const uint8> data) {
			AcceptMessage(data);
		};
	}


	WebSocketTransport(const WebSocketTransport&) = delete;
	WebSocketTransport& operator=(const WebSocketTransport&) = delete;


	// Builds the URL from host, port and the path given to the constructor, then runs the WebSocket handshake with the "mqtt"
	// subprotocol. host is the name or the IPv4 address of the server.
	ResultStatus Open(const char* host, uint16 port) {
		ResultStatus status = BuildUrl(host, port);
		if (status != ResultStatus::ok) {
			return status;
		}

		failure = ResultStatus::ok;
		failureCloseCode = kCloseNormal;
		receiveReadPosition = 0;
		receiveLength = 0;

		WebSocketClient::ConnectOptions options;
		options.subprotocols = kSubprotocols;
		options.randomSource = randomSource;
		options.clockMs = clockMs;
		options.connectTimeoutMs = adapter.GetParameters().connectTimeoutMs;
		options.maxMessageSize = static_cast<uint32>(ReceiveBufferSize);

		status = client.Connect(url.data(), options);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (client.GetSubprotocol() != "mqtt") {
			client.Close(kCloseProtocolError);
			return ResultStatus::protocolError;
		}

		return ResultStatus::ok;
	}


	// Closes the WebSocket connection (see the note above) and clears the receive buffer.
	ResultStatus Close() {
		ResultStatus status = client.Close(kCloseNormal);
		receiveReadPosition = 0;
		receiveLength = 0;
		failure = ResultStatus::ok;
		return status;
	}


	bool IsOpen() const {
		return client.IsOpen();
	}


	// Sends bytes as one binary message. Empty bytes send nothing and return ok. The write waits up to timeoutMs (0: the adapter's
	// connect timeout).
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		adapter.SetIoTimeout(timeoutMs);
		if (bytes.empty()) {
			return ResultStatus::ok;
		}

		return client.SendBinary(bytes);
	}


	// Returns the bytes of received binary messages, at most buffer.size(). When nothing is buffered, it polls the socket for up to
	// timeoutMs. Returns 0 when nothing arrived in time.
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		if (buffer.empty()) {
			return static_cast<uint32>(0);
		}

		if (!HasBuffered()) {
			receiveReadPosition = 0;
			receiveLength = 0;
			if (failure != ResultStatus::ok) {
				return failure;
			}

			ResultStatus status = client.Poll(timeoutMs);
			if (status != ResultStatus::ok && status != ResultStatus::timeout) {
				failure = (status == ResultStatus::connectionClosed) ? ResultStatus::noConnection : status;
			}

			if (failure != ResultStatus::ok && client.IsOpen()) {
				client.Close(failureCloseCode);
			}
		}

		if (HasBuffered()) {
			size_t count = std::min(receiveLength - receiveReadPosition, buffer.size());
			std::memcpy(buffer.data(), receiveBuffer.data() + receiveReadPosition, count);
			receiveReadPosition += count;
			return static_cast<uint32>(count);
		}

		if (failure != ResultStatus::ok) {
			return failure;
		}

		return static_cast<uint32>(0);
	}


private:
	bool HasBuffered() const {
		return receiveReadPosition < receiveLength;
	}


	// Copies one received message into the receive buffer. A message that does not fit fails the connection (see the note above).
	void AcceptMessage(std::span<const uint8> data) {
		if (failure != ResultStatus::ok) {
			return;
		}

		if (data.size() > ReceiveBufferSize - receiveLength) {
			failure = ResultStatus::bufferOverflow;
			failureCloseCode = kCloseMessageTooBig;
			return;
		}

		if (!data.empty()) {
			std::memcpy(receiveBuffer.data() + receiveLength, data.data(), data.size());
			receiveLength += data.size();
		}
	}


	void RefuseText() {
		if (failure == ResultStatus::ok) {
			failure = ResultStatus::protocolError;
			failureCloseCode = kCloseUnsupportedData;
		}
	}


	// Appends text to the URL buffer, keeping one byte for the terminating NUL. False when it does not fit.
	static bool AppendText(std::array<char, kUrlBufferSize>& buffer, size_t& length, std::string_view text) {
		if (text.size() > buffer.size() - 1 - length) {
			return false;
		}

		if (!text.empty()) {
			std::memcpy(buffer.data() + length, text.data(), text.size());
		}

		length += text.size();
		return true;
	}


	ResultStatus BuildUrl(const char* host, uint16 port) {
		if (host == nullptr || !pathFits || pathLength == 0 || path[0] != '/') {
			return ResultStatus::invalidParameter;
		}

		std::string_view hostText(host);
		if (hostText.empty() || hostText.size() > kMaxHostLength) {
			return ResultStatus::invalidParameter;
		}

		// The port in decimal, written from the last digit back.
		std::array<char, 5> digits{};
		size_t start = digits.size();
		uint16 remaining = port;
		do {
			start--;
			digits[start] = static_cast<char>('0' + remaining % 10);
			remaining = static_cast<uint16>(remaining / 10);
		} while (remaining != 0);

		std::string_view scheme = secure ? std::string_view("wss://") : std::string_view("ws://");
		std::string_view portText(digits.data() + start, digits.size() - start);
		std::string_view pathText(path.data(), pathLength);

		size_t length = 0;
		bool fits = AppendText(url, length, scheme) && AppendText(url, length, hostText) && AppendText(url, length, ":") &&
			AppendText(url, length, portText) && AppendText(url, length, pathText);
		if (!fits) {
			return ResultStatus::invalidParameter;
		}

		url[length] = '\0';
		return ResultStatus::ok;
	}
};


static_assert(Transport<WebSocketTransport<SocketAdapter, 1024>>, "WebSocketTransport over SocketAdapter must satisfy Mqtt::Transport");


}
