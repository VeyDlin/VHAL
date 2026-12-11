// The repo's WebSocketClient talks to the server side over the host socket port, on 127.0.0.1. One thread runs both ends: every
// read the client makes first gives the test server one step (accept, read the request, answer, then Process the connection),
// through SocketAdapterHost::beforeRead. A raw socket checks the refusals that the client itself cannot send.
#include <VhalCheck.h>
#include <Adapter/Port/Host/SocketAdapterHost.h>
#include <Adapter/Port/Host/SocketListenerAdapterHost.h>
#include <Protocols/Network/WebSocket/WebSocketClient.h>
#include <Protocols/Network/WebSocket/WebSocketConnection.h>
#include <Protocols/Network/WebSocket/WebSocketHandshake.h>
#include <Utilities/Memory/Heap.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


namespace {


using Bytes = std::vector<uint8>;


// The clock of the host: milliseconds of a monotonic clock, as the client's timeouts expect.
uint32 HostClockMs() {
	return static_cast<uint32>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}


// Random bits for the handshake key and the masks. Only the variety matters here.
uint32 NextRandom() {
	static uint32 calls = 0;
	calls++;
	return 0x9E3779B9u * calls;
}


// Splits the request head into the parts that the handshake checks. The views point into head, which must outlive the call.
WebSocketHandshake::Request ParseRequest(std::string_view head) {
	WebSocketHandshake::Request request;
	size_t lineEnd = head.find("\r\n");
	std::string_view requestLine = head.substr(0, lineEnd);
	size_t firstSpace = requestLine.find(' ');
	size_t secondSpace = requestLine.find(' ', firstSpace + 1);
	request.method = requestLine.substr(0, firstSpace);
	request.httpVersion = requestLine.substr(secondSpace + 1);

	std::string_view rest = head.substr(lineEnd + 2);
	while (!rest.empty() && rest.substr(0, 2) != "\r\n") {
		size_t end = rest.find("\r\n");
		std::string_view line = rest.substr(0, end);
		size_t colon = line.find(':');
		std::string_view name = line.substr(0, colon);
		std::string_view value = line.substr(colon + 1);
		while (!value.empty() && value.front() == ' ') {
			value.remove_prefix(1);
		}

		if (name == "Upgrade") {
			request.upgrade = value;
		} else if (name == "Connection") {
			request.connection = value;
		} else if (name == "Sec-WebSocket-Version") {
			request.version = value;
		} else if (name == "Sec-WebSocket-Key") {
			request.key = value;
		} else if (name == "Sec-WebSocket-Protocol") {
			request.protocol = value;
		}

		if (end == std::string_view::npos) {
			break;
		}

		rest.remove_prefix(end + 2);
	}

	return request;
}


// The server end. Step gives it one turn; the client's reads call Step, so the server never waits.
class LoopbackServer {
public:
	std::string requestHead;
	ResultStatus handshakeStatus = ResultStatus::noInit;
	std::vector<uint16> closes;
	std::vector<Bytes> messages;
	std::vector<bool> messageTexts;


private:
	SocketListenerAdapterHost<2>& listener;
	SocketAdapter* accepted = nullptr;
	std::optional<WebSocketConnection<1024>> connection;
	Bytes partial;
	bool partialText = false;


public:
	explicit LoopbackServer(SocketListenerAdapterHost<2>& listenerRef) : listener(listenerRef) {
	}


	void Step() {
		if (connection.has_value()) {
			connection->Process();
			return;
		}

		if (accepted == nullptr) {
			Result<SocketAdapter*> result = listener.Accept();
			if (result.IsErr()) {
				return;
			}

			accepted = result.Value();
			accepted->SetIoTimeout(0);
		}

		uint8 buffer[512];
		Result<uint32> read = accepted->ReadByteArray(buffer, static_cast<uint32>(sizeof(buffer)));
		if (read.IsErr()) {
			return;
		}

		requestHead.append(reinterpret_cast<const char*>(buffer), read.Value());
		size_t end = requestHead.find("\r\n\r\n");
		if (end == std::string::npos) {
			return;
		}

		std::string_view selected;
		const std::array<std::string_view, 1> supported = { "chat" };
		handshakeStatus = WebSocketHandshake::Answer(*accepted, ParseRequest(std::string_view(requestHead.data(), end + 4)), supported, selected);
		if (handshakeStatus != ResultStatus::ok) {
			return;
		}

		connection.emplace(*accepted, HostClock(), 5000, 1000);
		connection->onMessage = [this](std::span<const uint8> piece, bool text, bool first, bool last) {
			if (first) {
				partial.clear();
				partialText = text;
			}

			partial.insert(partial.end(), piece.begin(), piece.end());
			if (!last) {
				return;
			}

			// Echo the whole message back in the kind it arrived in.
			messages.push_back(partial);
			messageTexts.push_back(partialText);
			if (partialText) {
				connection->SendText(std::string_view(reinterpret_cast<const char*>(partial.data()), partial.size()));
			} else {
				connection->SendBinary(std::span<const uint8>(partial));
			}
		};
		connection->onClose = [this](uint16 code) {
			closes.push_back(code);
		};
	}


	bool Serving() const {
		return connection.has_value();
	}


private:
	static Callback::Function<uint32()> HostClock() {
		return []() {
			return HostClockMs();
		};
	}
};


// A listener on a free port, a client socket whose reads drive the server, and the WebSocket client on it.
struct Loopback {
	SocketListenerAdapterHost<2> listener;
	uint16 port = 0;
	SocketAdapterHost socket;
	Memory::Heap<Memory::IncrementalDefrag<8>> heap{ 262144 };
	Memory::AllocatorOf<Memory::Heap<Memory::IncrementalDefrag<8>>> memory{ heap };
	LoopbackServer server{ listener };
	WebSocketClient client{ socket, memory };
	std::vector<std::string> texts;
	std::vector<Bytes> binaries;
	std::vector<uint16> closes;


	Loopback() {
		SocketListenerAdapter::Parameters parameters;
		parameters.port = 0;
		parameters.backlog = 4;
		VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
		listener.SetAcceptTimeout(0);
		Result<uint16> bound = listener.GetLocalPort();
		VHAL_CHECK(bound.IsOk());
		port = bound.IsOk() ? bound.Value() : static_cast<uint16>(0);

		VHAL_CHECK_EQ(socket.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
		socket.SetIoTimeout(2000);
		socket.beforeRead = [this]() {
			server.Step();
		};

		client.onText = [this](std::string_view text) {
			texts.emplace_back(text);
		};
		client.onBinary = [this](std::span<const uint8> data) {
			binaries.emplace_back(data.begin(), data.end());
		};
		client.onClose = [this](uint16 code, std::string_view reason) {
			(void)reason;
			closes.push_back(code);
		};
	}


	Loopback(const Loopback&) = delete;
	Loopback& operator=(const Loopback&) = delete;


	std::string Url() const {
		return "ws://127.0.0.1:" + std::to_string(port) + "/chat";
	}


	ResultStatus Connect(uint32 fragmentSize = 0) {
		WebSocketClient::ConnectOptions options;
		options.randomSource = []() {
			return NextRandom();
		};
		options.clockMs = []() {
			return HostClockMs();
		};
		options.fragmentSize = fragmentSize;
		std::span<const std::string_view> none;
		options.subprotocols = none;
		return client.Connect(Url().c_str(), options);
	}


	// Lets the client read the echoes; each read gives the server a step.
	void Poll() {
		for (int turn = 0; turn < 4; turn++) {
			client.Poll(200);
		}
	}
};


// Raw socket, for the handshake refusals and the frames the client never sends.
struct RawPeer {
	SocketAdapterHost socket;
	LoopbackServer& server;


	RawPeer(uint16 port, LoopbackServer& serverRef) : server(serverRef) {
		VHAL_CHECK_EQ(socket.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
		VHAL_CHECK_EQ(socket.Open("127.0.0.1", port), ResultStatus::ok);
		socket.SetIoTimeout(2000);
		socket.beforeRead = [this]() {
			server.Step();
		};
	}


	// Reads until the blank line that ends a response head.
	std::string ReadHead() {
		std::string text;
		for (int read = 0; read < 64 && text.find("\r\n\r\n") == std::string::npos; read++) {
			uint8 buffer[256];
			Result<uint32> result = socket.ReadByteArray(buffer, static_cast<uint32>(sizeof(buffer)));
			if (result.IsOk()) {
				text.append(reinterpret_cast<const char*>(buffer), result.Value());
			}
		}

		return text;
	}


	Bytes ReadBytes(size_t count) {
		Bytes bytes(count);
		VHAL_CHECK_EQ(socket.ReadExact(bytes.data(), static_cast<uint32>(count)), ResultStatus::ok);
		return bytes;
	}


	void Write(std::string_view text) {
		socket.WriteByteArray(reinterpret_cast<const uint8*>(text.data()), static_cast<uint32>(text.size()));
	}


	void WriteBytes(const Bytes& bytes) {
		socket.WriteByteArray(bytes.data(), static_cast<uint32>(bytes.size()));
	}
};


const std::string_view kUpgradeRequest =
	"GET /chat HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
	"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";


Bytes Text(std::string_view text) {
	return Bytes(text.begin(), text.end());
}


// ---------------------------------------------------------------------------------------------------------------------


void EchoesTextAndBinaryMessages() {
	Loopback run;
	VHAL_CHECK(run.Connect() == ResultStatus::ok);
	VHAL_CHECK(run.client.SendText("hello") == ResultStatus::ok);
	VHAL_CHECK(run.client.SendBinary(std::span<const uint8>(Bytes{ 1, 2, 3 })) == ResultStatus::ok);
	run.Poll();
	VHAL_CHECK(run.server.handshakeStatus == ResultStatus::ok);
	VHAL_CHECK(run.texts.size() == 1 && run.texts[0] == "hello");
	VHAL_CHECK(run.binaries.size() == 1 && run.binaries[0] == (Bytes{ 1, 2, 3 }));
	VHAL_CHECK(run.server.messages.size() == 2);
}


// The client splits the message into 4-byte frames; the server reassembles it and echoes it as one text.
void EchoesAFragmentedMessageAsOneText() {
	Loopback run;
	VHAL_CHECK(run.Connect(4) == ResultStatus::ok);
	VHAL_CHECK(run.client.SendText("0123456789") == ResultStatus::ok);
	run.Poll();
	VHAL_CHECK(run.texts.size() == 1 && run.texts[0] == "0123456789");
	VHAL_CHECK(run.server.messages.size() == 1);
}


void AnswersAPingWithAPongTheClientConsumes() {
	Loopback run;
	VHAL_CHECK(run.Connect() == ResultStatus::ok);
	VHAL_CHECK(run.client.SendPing(std::span<const uint8>(Text("p"))) == ResultStatus::ok);
	run.Poll();
	VHAL_CHECK(run.client.IsOpen());
	VHAL_CHECK(run.texts.empty() && run.binaries.empty());
	VHAL_CHECK(run.server.messages.empty());
}


// The client's close is answered by the server with the same code, so both ends see 1000.
void ClosesWithTheServersEcho() {
	Loopback run;
	VHAL_CHECK(run.Connect() == ResultStatus::ok);
	VHAL_CHECK(run.client.Close(1000) == ResultStatus::ok);
	VHAL_CHECK(!run.client.IsOpen());
	VHAL_CHECK(run.closes.size() == 1 && run.closes[0] == 1000);
	VHAL_CHECK(run.server.closes.size() == 1 && run.server.closes[0] == 1000);
}


// A raw handshake with another version is refused with 426 and the version, and the server reports no connection.
void RefusesAnotherVersionWith426() {
	Loopback run;
	std::string request(kUpgradeRequest);
	size_t version = request.find("Sec-WebSocket-Version: 13");
	request.replace(version, std::string_view("Sec-WebSocket-Version: 13").size(), "Sec-WebSocket-Version: 8");
	RawPeer raw(run.port, run.server);
	raw.Write(request);
	VHAL_CHECK(raw.ReadHead() == "HTTP/1.1 426 Upgrade Required\r\nSec-WebSocket-Version: 13\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
	VHAL_CHECK(run.server.handshakeStatus == ResultStatus::notSupported);
	VHAL_CHECK(!run.server.Serving());
}


// After a valid handshake, a client frame without the mask bit is refused with 1002, and the server's close is that code.
void RefusesAnUnmaskedFrameWith1002() {
	Loopback run;
	RawPeer raw(run.port, run.server);
	raw.Write(kUpgradeRequest);
	std::string head = raw.ReadHead();
	VHAL_CHECK(head.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
	raw.WriteBytes(Bytes{ 0x81, 0x02, 'h', 'i' });
	VHAL_CHECK(raw.ReadBytes(4) == (Bytes{ 0x88, 0x02, 0x03, 0xEA }));
	// The server waits for the peer's end of the stream after its close, so the raw peer ends it.
	VHAL_CHECK(run.server.closes.empty());
	raw.socket.Close();
	run.server.Step();
	VHAL_CHECK(run.server.closes.size() == 1 && run.server.closes[0] == 1002);
}


// A message over the server's bound (1024 bytes here) is refused with 1009. The client sees the close with that code.
void RefusesAMessageOverTheBoundWith1009() {
	Loopback run;
	VHAL_CHECK(run.Connect() == ResultStatus::ok);
	Bytes big(2000, 0x41);
	VHAL_CHECK(run.client.SendBinary(std::span<const uint8>(big)) == ResultStatus::ok);
	run.Poll();
	VHAL_CHECK(run.closes.size() == 1 && run.closes[0] == 1009);
	// The server reads the rest of the refused message and the client's end of the stream, then reports its close.
	for (int step = 0; step < 64 && run.server.closes.empty(); step++) {
		run.server.Step();
	}

	VHAL_CHECK(run.server.closes.size() == 1 && run.server.closes[0] == 1009);
	VHAL_CHECK(!run.client.IsOpen());
}


}  // namespace


int main() {
	EchoesTextAndBinaryMessages();
	EchoesAFragmentedMessageAsOneText();
	AnswersAPingWithAPongTheClientConsumes();
	ClosesWithTheServersEcho();
	RefusesAnotherVersionWith426();
	RefusesAnUnmaskedFrameWith1002();
	RefusesAMessageOverTheBoundWith1009();
	return VhalCheck::Finish("TestLoopback");
}
