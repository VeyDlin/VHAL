#include <UsbNetwork/Network/WebService.h>
#include <Board.h>
#include <OS/Rtos.h>
#include <System/System.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/TextNumber/IntegerParser.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string_view>


using namespace std::chrono_literals;


namespace DemoUsbNetwork {
namespace {
	constexpr uint16 HttpPort = 80U;
	constexpr uint32 HttpBacklog = 2U;
	// The response deadline of one response. A /bytes response of the largest count must finish within it, while a peer that does not read
	// holds the HTTP thread for at most this long.
	constexpr uint32 ResponseDeadlineMs = 10000U;
	constexpr uint32 MaximumBytes = 1048576U;
	constexpr std::size_t ChunkBytes = 256U;
	constexpr std::size_t StatusBytes = 1024U;
	constexpr std::chrono::milliseconds RetryInterval = 200ms;
	constexpr uint32 ActivityWaitMs = 100U;


	// The index page is written in parts: the chip and the note on the random words come from the board, the rest is text.
	constexpr std::string_view IndexHead = "<!DOCTYPE html>\n"
		"<html><head><meta charset=\"utf-8\"><title>NCM TCP/IP demo</title></head>\n"
		"<body><h1>NCM TCP/IP demo</h1>\n"
		"<p>A TCP/IP stack in a thread of the chip ";
	constexpr std::string_view IndexMiddle = ", over USB CDC-NCM.</p>\n"
		"<ul><li><a href=\"/status\">/status</a>: uptime, unused stacks, counters (JSON)</li>\n"
		"<li><a href=\"/bytes?count=65536\">/bytes?count=N</a>: N bytes of a pattern, up to 1048576</li>\n"
		"<li>Echo on port 7, discard on port 9, characters on port 19 (RFC 862, 863, 864)</li></ul>\n"
		"<p>";
	constexpr std::string_view IndexTail = "</p>\n</body></html>\n";


	std::span<const uint8> AsBytes(std::string_view text) {
		return std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size());
	}


	// Sends a complete response with a body of known size, given as parts that are written one after another.
	ResultStatus SendParts(HttpExchange& exchange, std::string_view contentType, std::initializer_list<std::string_view> parts) {
		std::size_t total = 0U;
		for (std::string_view part : parts) {
			total += part.size();
		}

		ResultStatus status = exchange.Begin(200U);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = exchange.AddHeader("Content-Type", contentType);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = exchange.StartBody(total);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::string_view part : parts) {
			status = exchange.WriteBody(AsBytes(part));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return exchange.FinishBody();
	}


	// Text of a fixed buffer. A piece that does not fit is cut at the end of the buffer, which the sizes of the status page keep from happening.
	void Append(std::array<char, StatusBytes>& text, std::size_t& length, std::string_view piece) {
		for (char character : piece) {
			if (length >= text.size()) {
				return;
			}

			text[length] = character;
			length++;
		}
	}


	void AppendNumber(std::array<char, StatusBytes>& text, std::size_t& length, uint64 value) {
		std::array<char, 20> digits{};
		std::size_t count = 0U;
		do {
			digits[count] = static_cast<char>('0' + value % 10U);
			value = value / 10U;
			count++;
		} while (value != 0U);

		while (count > 0U) {
			count--;
			Append(text, length, std::string_view(&digits[count], 1U));
		}
	}


	// A count as a JSON value: the number, or null when the result is not ok (the port gives no count, or it is not known yet).
	void AppendCount(std::array<char, StatusBytes>& text, std::size_t& length, Result<uint32> count) {
		if (count.IsOk()) {
			AppendNumber(text, length, count.Value());
		} else {
			Append(text, length, "null");
		}
	}
}


void IndexPage(HttpExchange& exchange) {
	static_cast<void>(SendParts(exchange, "text/html; charset=utf-8", { IndexHead, Board::ChipName, IndexMiddle, Board::RandomSourceNote, IndexTail }));
}


// The stack is held only for the copy of its statistics. The rest is text, from the copies and the unused counts.
void StatusPage(HttpExchange& exchange) {
	static std::array<char, StatusBytes> text{};
	std::size_t length = 0U;

	TcpIp::InterfaceStatistics stackCounts = GetRunner().Call([](Stack& stack) -> TcpIp::InterfaceStatistics {
		return stack.GetStatistics();
	});
	NetworkNcm::Counters linkCounts = GetNetwork().GetCounters();

	Append(text, length, "{\"uptimeMs\":");
	AppendNumber(text, length, System::GetMs());
	Append(text, length, ",\"chip\":\"");
	Append(text, length, Board::ChipName);
	Append(text, length, "\",\"entropySamples\":");
	AppendCount(text, length, Board::RandomSamples());

	Append(text, length, ",\"threads\":[{\"name\":\"tcpip\",\"unusedStackBytes\":");
	AppendCount(text, length, GetRunner().GetUnusedStackBytes());
	Append(text, length, "}");
	bool first = false;
	for (const ThreadEntry& entry : GetThreads()) {
		if (!first) {
			Append(text, length, ",");
		}

		first = false;
		Append(text, length, "{\"name\":\"");
		Append(text, length, entry.name);
		Append(text, length, "\",\"unusedStackBytes\":");
		AppendCount(text, length, entry.thread->GetUnusedStackBytes());
		Append(text, length, "}");
	}

	Append(text, length, "],\"link\":{\"framesReceived\":");
	AppendNumber(text, length, linkCounts.framesReceived);
	Append(text, length, ",\"framesSent\":");
	AppendNumber(text, length, linkCounts.framesSent);
	Append(text, length, ",\"framesDroppedReceive\":");
	AppendNumber(text, length, linkCounts.framesDroppedReceive);
	Append(text, length, ",\"framesDroppedSend\":");
	AppendNumber(text, length, linkCounts.framesDroppedSend);
	Append(text, length, ",\"ntbsReceived\":");
	AppendNumber(text, length, linkCounts.ntbsReceived);
	Append(text, length, ",\"ntbsSent\":");
	AppendNumber(text, length, linkCounts.ntbsSent);

	Append(text, length, "},\"stack\":{\"framesReceived\":");
	AppendNumber(text, length, stackCounts.framesReceived);
	Append(text, length, ",\"framesMalformed\":");
	AppendNumber(text, length, stackCounts.framesMalformed);
	Append(text, length, ",\"framesNotForUs\":");
	AppendNumber(text, length, stackCounts.framesNotForUs);
	Append(text, length, ",\"arpRepliesSent\":");
	AppendNumber(text, length, stackCounts.arpRepliesSent);
	Append(text, length, ",\"echoRepliesSent\":");
	AppendNumber(text, length, stackCounts.echoRepliesSent);
	Append(text, length, ",\"pendingPacketsDropped\":");
	AppendNumber(text, length, stackCounts.pendingPacketsDropped);
	Append(text, length, "}}\n");

	static_cast<void>(SendParts(exchange, "application/json", { std::string_view(text.data(), length) }));
}


// The count is a query value from 1 to MaximumBytes. The body is a pattern of the byte offsets, written in chunks of ChunkBytes, so the
// response needs no buffer of its own. A write that fails ends the response, and the server closes the connection.
void BytesPage(HttpExchange& exchange) {
	uint32 count = 0U;
	IntegerOptions<uint32> options{ .minimum = 1U, .maximum = MaximumBytes };
	if (!exchange.ReadQuery("count", count, options)) {
		return;
	}

	if (exchange.Begin(200U) != ResultStatus::ok) {
		return;
	}

	if (exchange.AddHeader("Content-Type", "application/octet-stream") != ResultStatus::ok) {
		return;
	}

	if (exchange.StartBody(count) != ResultStatus::ok) {
		return;
	}

	std::array<uint8, ChunkBytes> chunk{};
	uint32 offset = 0U;
	while (offset < count) {
		std::size_t size = count - offset < ChunkBytes ? static_cast<std::size_t>(count - offset) : ChunkBytes;
		for (std::size_t index = 0U; index < size; index++) {
			chunk[index] = static_cast<uint8>(offset + index);
		}

		if (exchange.WriteBody(std::span<const uint8>(chunk).first(size)) != ResultStatus::ok) {
			return;
		}

		offset += static_cast<uint32>(size);
	}

	static_cast<void>(exchange.FinishBody());
}


WebThread::WebThread(Runner& given) : runner(given), listener(given), server(listener) {
}


// Opens port 80 when the stack takes it (retrying until the link is up), sets the response deadline, then serves. Between two passes it sleeps
// until the stack has activity or ActivityWaitMs has passed.
void WebThread::Execute() {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = HttpPort;
	parameters.backlog = HttpBacklog;
	while (listener.SetParameters(parameters) != ResultStatus::ok) {
		OS::Rtos::Sleep(RetryInterval);
	}

	server.SetResponseDeadlineMs(ResponseDeadlineMs);

	uint32 seen = 0U;
	while (true) {
		if (!server.Process()) {
			seen = runner.WaitForActivity(seen, ActivityWaitMs);
		}
	}
}
}
