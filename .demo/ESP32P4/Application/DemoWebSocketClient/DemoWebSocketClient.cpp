#include <DemoWebSocketClient/DemoWebSocketClient.h>
#include <Adapter/Port/ESP32/Common/SocketAdapterESP.h>
#include <Adapter/Port/ESP32/Common/WiFiAdapterESP.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/WebSocket/WebSocketClient.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string_view>
#include "esp_attr.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "sdkconfig.h"


namespace DemoWebSocketClient {
namespace {


// The waits, in milliseconds. A missing answer ends its wait and is printed as a FAIL line.
constexpr uint32 wifiWaitMs = 20000U;
constexpr uint32 socketTimeoutMs = 5000U;
constexpr uint32 answerWaitMs = 5000U;
constexpr uint32 closeTimeoutMs = 3000U;
constexpr uint32 pollSliceMs = 20U;

// The sizes of the messages of the checks, and of the heap of the clients.
constexpr uint32 maxMessageBytes = 16384U;
constexpr uint32 heapBytes = 98304U;
constexpr uint32 binaryBytes = 1000U;
constexpr uint32 longBytes = 8000U;
constexpr uint32 throughputBytes = 4096U;
constexpr uint32 throughputEchoes = 100U;
constexpr uint32 textBytes = 64U;
constexpr uint16 normalCloseCode = 1000U;

// The access point of the server demo and the messages of the checks.
const char* wifiSsid = CONFIG_VHAL_DEMO_WIFI_SSID;
const char* wifiPassword = CONFIG_VHAL_DEMO_WIFI_PASSWORD;
constexpr std::string_view httpUrl = "http://192.168.4.1/hello";
constexpr std::string_view helloBody = "hello";
const char* webSocketUrl = "ws://192.168.4.1/ws";
constexpr std::string_view pingText = "ping-1";
constexpr std::string_view broadcastCommand = "broadcast:all";
constexpr std::string_view broadcastText = "all";
constexpr std::string_view pingPayload = "vhal-ping";

// The pong the server answers to pingPayload: the FIN bit with the pong opcode, the length, and the payload. The server's frames are not masked.
constexpr std::array<uint8, 2U + 9U> pongFrame = { 0x8AU, 0x09U, 'v', 'h', 'a', 'l', '-', 'p', 'i', 'n', 'g' };

// The number of checks that passed, and the number that ran.
uint32 passCount = 0U;
uint32 checkCount = 0U;


// The Wi-Fi station, the socket of the HTTP client, and the two sockets of the WebSocket clients. The first client's socket is watched for the pong.
AWifi wifi;
ASocket httpSocket;
ASocket firstSocket;
ASocket secondSocket;

// The heap of the clients' messages and the allocator that the clients take. The heap uses a static buffer in the PSRAM: an allocation of
// this size in a static constructor runs before app_main() and fails, and the internal RAM is left to the Wi-Fi coprocessor stack.
EXT_RAM_BSS_ATTR alignas(8) uint8 heapBuffer[heapBytes];
Memory::Heap<Memory::IncrementalDefrag<8>> heap(heapBuffer);
Memory::AllocatorOf<Memory::Heap<Memory::IncrementalDefrag<8>>> memory(heap);


// The bytes that the sends carry: the test pattern, written before each send.
std::array<uint8, longBytes> outgoing{};


// Forwards every call to the socket of a connection, and watches the bytes that the client reads for the server's pong. The WebSocket client
// does not report pongs, so the bytes are the only place where the answer shows.
class PongWatchSocket : public SocketAdapter {
private:
	SocketAdapter& inner;
	std::size_t matched = 0U;
	bool pongSeen = false;


public:
	explicit PongWatchSocket(SocketAdapter& innerSocket)
		: inner(innerSocket) {
	}


	bool IsPongSeen() const {
		return pongSeen;
	}


	void ResetPong() {
		matched = 0U;
		pongSeen = false;
	}


	ResultStatus SetParameters(Parameters val) override {
		parameters = val;
		return inner.SetParameters(val);
	}


	void SetIoTimeout(uint32 val) override {
		ioTimeout = val;
		inner.SetIoTimeout(val);
	}


	ResultStatus Open(const char *host, uint16 port) override {
		return inner.Open(host, port);
	}


	ResultStatus Close() override {
		return inner.Close();
	}


	bool IsOpen() const override {
		return inner.IsOpen();
	}


	Result<Ipv4Address> Resolve(const char *host) override {
		return inner.Resolve(host);
	}


	ResultStatus WriteByteArray(const uint8 *buffer, uint32 size) override {
		return inner.WriteByteArray(buffer, size);
	}


	Result<uint32> ReadByteArray(uint8 *buffer, uint32 size) override {
		Result<uint32> received = inner.ReadByteArray(buffer, size);
		if (received.IsOk()) {
			Scan(buffer, received.Value());
		}

		return received;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


private:
	// Matches the pong frame across reads. The first byte of the frame is the only one that can start a new match.
	void Scan(const uint8 *buffer, uint32 size) {
		for (uint32 index = 0U; index < size && !pongSeen; index++) {
			if (buffer[index] == pongFrame[matched]) {
				matched++;
				if (matched == pongFrame.size()) {
					pongSeen = true;
				}
			} else {
				matched = (buffer[index] == pongFrame[0]) ? 1U : 0U;
			}
		}
	}
};


// The messages that one client received: the count of each kind, and the last of each.
struct Inbox {
	uint32 textCount = 0U;
	uint32 binaryCount = 0U;
	uint32 lastTextBytes = 0U;
	std::array<char, textBytes> lastText{};
	uint32 lastBinaryBytes = 0U;
	std::array<uint8, longBytes> lastBinary{};
};


PongWatchSocket firstWatch(firstSocket);
WebSocketClient firstClient(firstWatch, memory);
WebSocketClient secondClient(secondSocket, memory);
Inbox firstInbox;
Inbox secondInbox;


uint32 NowMs() {
	return static_cast<uint32>(esp_timer_get_time() / 1000);
}


uint32 RandomBits() {
	return esp_random();
}


// The byte of the test pattern at index: index * 7 + 3, modulo 256.
uint8 PatternByte(std::size_t index) {
	return static_cast<uint8>(index * 7U + 3U);
}


void FillPattern(std::span<uint8> target) {
	for (std::size_t index = 0U; index < target.size(); index++) {
		target[index] = PatternByte(index);
	}
}


bool MatchesPattern(std::span<const uint8> data) {
	for (std::size_t index = 0U; index < data.size(); index++) {
		if (data[index] != PatternByte(index)) {
			return false;
		}
	}

	return true;
}


// Prints the result of one check and counts it.
void Pass(const char* name, const char* detail) {
	checkCount++;
	passCount++;
	if (detail[0] == '\0') {
		printf("PASS %s\n", name);
	} else {
		printf("PASS %s %s\n", name, detail);
	}
}


void Fail(const char* name, const char* detail) {
	checkCount++;
	printf("FAIL %s: %s\n", name, detail);
}


void FailStatus(const char* name, const char* what, ResultStatus status) {
	char detail[96] = {};
	snprintf(detail, sizeof(detail), "%s, status %u", what, static_cast<unsigned int>(status));
	Fail(name, detail);
}


void Skip(const char* name) {
	Fail(name, "skipped, an earlier check of the test failed");
}


// Polls the first client until done() holds, or the wait of timeoutMs ends. When other is set, it is polled too, so a message for it is read
// while the first client waits. A client that is not open ends the wait.
template <typename Done>
bool WaitFor(Done done, uint32 timeoutMs, WebSocketClient& client, WebSocketClient* other) {
	uint32 startMs = NowMs();
	while (!done()) {
		if (!client.IsOpen() || NowMs() - startMs >= timeoutMs) {
			return false;
		}

		client.Poll(pollSliceMs);
		if (other != nullptr && other->IsOpen()) {
			other->Poll(0U);
		}
	}

	return true;
}


WebSocketClient::ConnectOptions MakeOptions() {
	WebSocketClient::ConnectOptions options;
	options.randomSource = []() {
		return RandomBits();
	};
	options.clockMs = []() {
		return NowMs();
	};
	options.connectTimeoutMs = socketTimeoutMs;
	options.handshakeTimeoutMs = socketTimeoutMs;
	options.closeTimeoutMs = closeTimeoutMs;
	options.maxMessageSize = maxMessageBytes;
	return options;
}


// Routes a client's messages to its inbox.
void Attach(WebSocketClient& client, Inbox& inbox) {
	client.onText = [&inbox](std::string_view text) {
		inbox.textCount++;
		std::size_t length = std::min(text.size(), static_cast<std::size_t>(textBytes));
		std::memcpy(inbox.lastText.data(), text.data(), length);
		inbox.lastTextBytes = static_cast<uint32>(length);
	};
	client.onBinary = [&inbox](std::span<const uint8> data) {
		inbox.binaryCount++;
		std::size_t length = std::min(data.size(), static_cast<std::size_t>(longBytes));
		std::memcpy(inbox.lastBinary.data(), data.data(), length);
		inbox.lastBinaryBytes = static_cast<uint32>(length);
	};
}


bool LastTextIs(const Inbox& inbox, std::string_view expected) {
	return inbox.lastTextBytes == expected.size()
		&& std::memcmp(inbox.lastText.data(), expected.data(), expected.size()) == 0;
}


bool CheckWifi() {
	ResultStatus status = wifi.SetParameters({});
	if (status == ResultStatus::ok) {
		wifi.SetTimeout(wifiWaitMs);
		status = wifi.Connect({
			.ssid = wifiSsid,
			.password = wifiPassword
		});
	}

	if (status != ResultStatus::ok) {
		FailStatus("wifi", "connect", status);
		return false;
	}

	Result<WiFiAdapter::IpInfo> info = wifi.GetIpInfo();
	if (info.IsErr()) {
		FailStatus("wifi", "no address", info.Error());
		return false;
	}

	const Ipv4Address& address = info.Value().address;
	char detail[48] = {};
	snprintf(detail, sizeof(detail), "address %u.%u.%u.%u", address.bytes[0], address.bytes[1], address.bytes[2], address.bytes[3]);
	Pass("wifi", detail);
	return true;
}


bool CheckHttp() {
	HttpClient::Request request;
	request.url = httpUrl;

	HttpClient http(httpSocket, memory);
	http.options.connectTimeoutMs = socketTimeoutMs;
	http.options.timeoutMs = socketTimeoutMs;

	ResultStatus status = http.Send(request);
	if (status != ResultStatus::ok) {
		FailStatus("http", "request", status);
		return false;
	}

	if (http.GetStatusCode() != 200U) {
		char detail[48] = {};
		snprintf(detail, sizeof(detail), "status code %u", static_cast<unsigned int>(http.GetStatusCode()));
		Fail("http", detail);
		return false;
	}

	std::array<uint8, 32U> body{};
	uint32 size = 0U;
	status = http.ReadBodyTo(body, size);
	if (status != ResultStatus::ok) {
		FailStatus("http", "body", status);
		return false;
	}

	if (size != helloBody.size() || std::memcmp(body.data(), helloBody.data(), helloBody.size()) != 0) {
		Fail("http", "body is not \"hello\"");
		return false;
	}

	Pass("http", "");
	return true;
}


bool CheckWebSocketConnect(WebSocketClient& client) {
	ResultStatus status = client.Connect(webSocketUrl, MakeOptions());
	if (status != ResultStatus::ok) {
		FailStatus("websocket connect", "handshake", status);
		return false;
	}

	Pass("websocket connect", "");
	return true;
}


bool CheckTextEcho(WebSocketClient& client, Inbox& inbox) {
	uint32 before = inbox.textCount;
	ResultStatus status = client.SendText(pingText);
	if (status != ResultStatus::ok) {
		FailStatus("text echo", "send", status);
		return false;
	}

	if (!WaitFor([&inbox, before]() { return inbox.textCount > before; }, answerWaitMs, client, nullptr)) {
		Fail("text echo", "no answer");
		return false;
	}

	if (!LastTextIs(inbox, pingText)) {
		Fail("text echo", "the answer is not the text sent");
		return false;
	}

	Pass("text echo", "");
	return true;
}


// Sends length bytes of the test pattern and checks that the echo is the same bytes.
bool CheckBinaryEcho(WebSocketClient& client, Inbox& inbox, const char* name, uint32 length) {
	std::span<uint8> payload(outgoing.data(), length);
	FillPattern(payload);

	uint32 before = inbox.binaryCount;
	ResultStatus status = client.SendBinary(payload);
	if (status != ResultStatus::ok) {
		FailStatus(name, "send", status);
		return false;
	}

	if (!WaitFor([&inbox, before]() { return inbox.binaryCount > before; }, answerWaitMs, client, nullptr)) {
		Fail(name, "no answer");
		return false;
	}

	if (inbox.lastBinaryBytes != length) {
		char detail[48] = {};
		snprintf(detail, sizeof(detail), "echo of %u bytes", static_cast<unsigned int>(inbox.lastBinaryBytes));
		Fail(name, detail);
		return false;
	}

	if (!MatchesPattern(std::span<const uint8>(inbox.lastBinary.data(), length))) {
		Fail(name, "the echo bytes differ from the pattern");
		return false;
	}

	Pass(name, "");
	return true;
}


bool CheckPing() {
	firstWatch.ResetPong();
	std::span<const uint8> payload(reinterpret_cast<const uint8*>(pingPayload.data()), pingPayload.size());
	ResultStatus status = firstClient.SendPing(payload);
	if (status != ResultStatus::ok) {
		FailStatus("ping pong", "ping", status);
		return false;
	}

	if (!WaitFor([]() { return firstWatch.IsPongSeen(); }, answerWaitMs, firstClient, nullptr)) {
		Fail("ping pong", "no pong for the ping");
		return false;
	}

	Pass("ping pong", "");
	return true;
}


// A second connection at the same time, and a broadcast sent by the first one that both must receive.
bool CheckBroadcast() {
	ResultStatus status = secondClient.Connect(webSocketUrl, MakeOptions());
	if (status != ResultStatus::ok) {
		FailStatus("two connections broadcast", "second handshake", status);
		return false;
	}

	uint32 firstBefore = firstInbox.textCount;
	uint32 secondBefore = secondInbox.textCount;
	status = firstClient.SendText(broadcastCommand);
	if (status != ResultStatus::ok) {
		FailStatus("two connections broadcast", "send", status);
		return false;
	}

	bool reached = WaitFor([&]() {
		return firstInbox.textCount > firstBefore && secondInbox.textCount > secondBefore;
	}, answerWaitMs, firstClient, &secondClient);
	if (!reached) {
		Fail("two connections broadcast", "one of the two connections got no message");
		return false;
	}

	if (!LastTextIs(firstInbox, broadcastText) || !LastTextIs(secondInbox, broadcastText)) {
		Fail("two connections broadcast", "the message is not \"all\"");
		return false;
	}

	Pass("two connections broadcast", "");
	return true;
}


// The round-trip rate: 100 echoes of 4096 bytes, counting the bytes sent and the bytes received, in Mbit/s.
bool CheckThroughput() {
	std::span<uint8> payload(outgoing.data(), throughputBytes);
	FillPattern(payload);

	int64 startUs = esp_timer_get_time();
	for (uint32 echo = 0U; echo < throughputEchoes; echo++) {
		uint32 before = firstInbox.binaryCount;
		ResultStatus status = firstClient.SendBinary(payload);
		if (status != ResultStatus::ok) {
			char detail[64] = {};
			snprintf(detail, sizeof(detail), "echo %u: send status %u", static_cast<unsigned int>(echo), static_cast<unsigned int>(status));
			Fail("throughput", detail);
			return false;
		}

		if (!WaitFor([before]() { return firstInbox.binaryCount > before; }, answerWaitMs, firstClient, nullptr)) {
			char detail[48] = {};
			snprintf(detail, sizeof(detail), "echo %u: no answer", static_cast<unsigned int>(echo));
			Fail("throughput", detail);
			return false;
		}

		if (firstInbox.lastBinaryBytes != throughputBytes || !MatchesPattern(std::span<const uint8>(firstInbox.lastBinary.data(), throughputBytes))) {
			char detail[48] = {};
			snprintf(detail, sizeof(detail), "echo %u: wrong bytes", static_cast<unsigned int>(echo));
			Fail("throughput", detail);
			return false;
		}
	}

	int64 elapsedUs = esp_timer_get_time() - startUs;
	if (elapsedUs <= 0) {
		Fail("throughput", "no time elapsed");
		return false;
	}

	// Bits per microsecond are megabits per second. Each echo counts its bytes sent and its bytes received.
	double bits = 2.0 * static_cast<double>(throughputBytes) * static_cast<double>(throughputEchoes) * 8.0;
	double mbitPerSecond = bits / static_cast<double>(elapsedUs);
	char detail[96] = {};
	snprintf(detail, sizeof(detail), "%.2f Mbit/s (%u echoes of %u bytes, %lld ms)", mbitPerSecond,
		static_cast<unsigned int>(throughputEchoes), static_cast<unsigned int>(throughputBytes), static_cast<long long>(elapsedUs / 1000));
	Pass("throughput", detail);
	return true;
}


bool CheckClose() {
	ResultStatus status = firstClient.Close(normalCloseCode);
	if (status != ResultStatus::ok) {
		FailStatus("close 1000", "close", status);
		return false;
	}

	if (firstClient.GetCloseCode() != normalCloseCode) {
		char detail[48] = {};
		snprintf(detail, sizeof(detail), "the server closed with %u", static_cast<unsigned int>(firstClient.GetCloseCode()));
		Fail("close 1000", detail);
		return false;
	}

	Pass("close 1000", "");
	return true;
}


void PrintSummary() {
	printf("SUMMARY %u/%u\n", static_cast<unsigned int>(passCount), static_cast<unsigned int>(checkCount));
}
}


void Run() {
	Attach(firstClient, firstInbox);
	Attach(secondClient, secondInbox);

	bool joined = CheckWifi();
	if (joined) {
		CheckHttp();
	} else {
		Skip("http");
	}

	bool open = joined && CheckWebSocketConnect(firstClient);
	if (!joined) {
		Skip("websocket connect");
	}

	if (open) {
		bool echoed = CheckTextEcho(firstClient, firstInbox);
		if (echoed) {
			CheckBinaryEcho(firstClient, firstInbox, "binary echo 1000", binaryBytes);
			CheckBinaryEcho(firstClient, firstInbox, "binary echo 8000", longBytes);
		} else {
			Skip("binary echo 1000");
			Skip("binary echo 8000");
		}

		CheckPing();
		CheckBroadcast();
		CheckThroughput();
		CheckClose();
	} else {
		Skip("text echo");
		Skip("binary echo 1000");
		Skip("binary echo 8000");
		Skip("ping pong");
		Skip("two connections broadcast");
		Skip("throughput");
		Skip("close 1000");
	}

	if (secondClient.IsOpen()) {
		secondClient.Close(normalCloseCode);
	}

	if (firstClient.IsOpen()) {
		firstClient.Close(normalCloseCode);
	}

	PrintSummary();

	// The test ends here. The task stays alive, so that the task does not return into the scheduler.
	while (true) {
		System::DelayMs(1000U);
	}
}
}
