#pragma once
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRequestParser.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <System/System.h>
#include <Utilities/Callback/Ref.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// An HTTP/1.x server over a SocketListenerAdapter. Process() is called from a loop: it accepts at most one connection while a slot is
// free, then steps each open connection once. It never waits for input: a read with no bytes returns at once, so the caller's loop
// keeps the other work of the device running.
//
// Each request is routed by Routes, a HttpRouteSet, and its handler runs inside Process(). A handler reads the request and writes the
// response through the HttpExchange it receives. A handler that takes the connection over (HttpExchange::TakeOver) leaves the server:
// the server stops reading and closing it, and the slot is free for the next connection once the new owner closes it.
//
// A response has one deadline, ResponseDeadlineMs after its handler starts (2000 ms by default). Each write of the response waits no
// longer than the time left, because a write has no non-blocking form. A write that fails closes the connection at once. Reads never
// wait. Every slot, parser and buffer is part of the object: the server uses no heap.
template <typename Routes, uint8 MaxConnections, std::size_t LineBytes, std::size_t CaptureBytes>
class HttpServer {
	static_assert(MaxConnections > 0, "HttpServer needs at least one connection slot");
	static_assert(LineBytes > 0U, "HttpServer needs a line limit above zero");
	static_assert(CaptureBytes > 0U, "HttpServer needs a capture limit above zero");


private:
	using Parser = HttpRequestParser<LineBytes, CaptureBytes>;
	using Event = typename Parser::Event;


	// The largest read of one step, in bytes.
	static constexpr uint32 ReadChunkBytes = 128U;

	// The limit of one write of a response that the server makes itself, in milliseconds. The I/O timeout is 0 again afterwards.
	static constexpr uint32 WriteTimeoutMs = 2000U;

	// The response deadline before SetResponseDeadlineMs() is called, in milliseconds.
	static constexpr uint32 DefaultResponseDeadlineMs = 2000U;

	// The idle and the request timeouts before SetTimeouts() is called.
	static constexpr uint32 DefaultTimeoutMs = 5000U;

	// The method names in the order of the allow mask bits, and the room that the Allow header value needs.
	static constexpr std::array<std::string_view, HttpRouteMethodCount> MethodNames = {
		"GET",
		"HEAD",
		"POST",
		"PUT",
		"DELETE",
		"OPTIONS"
	};
	static constexpr std::size_t AllowTextBytes = 48U;


	// Reads the captured header values of the connection's parser. The parser is in the connection, and the reader is given to each
	// exchange as a reference, so the reader lives as long as the connection does.
	class CapturedReader {
	public:
		explicit CapturedReader(const Parser& source)
			: parser(&source) {
		}


		bool operator()(std::size_t index, std::string_view& value) const {
			return parser->Captured(index, value);
		}


	private:
		const Parser *parser;
	};


	// The state of one connection slot. The socket is null when the slot is free.
	struct Connection {
		Connection()
			: reader(parser) {
		}


		Connection(const Connection&) = delete;
		Connection& operator=(const Connection&) = delete;


		SocketAdapter *socket = nullptr;
		Parser parser{ Routes::KeptHeaders() };
		CapturedReader reader;
		std::optional<HttpExchange> exchange;
		// True from the first byte of a request until its last body byte has been fed. The request timeout runs in that time.
		bool requestActive = false;
		uint32 idleStartMs = 0U;
		uint32 requestStartMs = 0U;
	};


	SocketListenerAdapter& listener;
	std::array<Connection, MaxConnections> connections;
	uint32 idleTimeoutMs = DefaultTimeoutMs;
	uint32 requestTimeoutMs = DefaultTimeoutMs;
	uint32 responseDeadlineMs = DefaultResponseDeadlineMs;


public:
	// Sets the listener's accept timeout to 0, so Process() never waits for a connection.
	explicit HttpServer(SocketListenerAdapter& listenerAdapter)
		: listener(listenerAdapter) {
		listener.SetAcceptTimeout(0U);
	}


	HttpServer(const HttpServer&) = delete;
	HttpServer& operator=(const HttpServer&) = delete;


	// idleMs: how long a connection may wait between two requests before it is closed without a response. requestMs: how long a request
	// may take from its first byte to its last before the server answers 408 and closes.
	void SetTimeouts(uint32 idleMs, uint32 requestMs) {
		idleTimeoutMs = idleMs;
		requestTimeoutMs = requestMs;
	}


	// The time from the start of a handler to the end of its response, in milliseconds. Every write of the response waits no longer than
	// the time left to this deadline.
	void SetResponseDeadlineMs(uint32 deadlineMs) {
		responseDeadlineMs = deadlineMs;
	}


	// Accepts at most one connection while a slot is free, then steps every open connection once.
	void Process() {
		uint32 now = System::GetTick32();
		AcceptOne(now);
		for (Connection& connection : connections) {
			StepConnection(connection, now);
		}
	}


private:
	static void Forget(Connection& connection) {
		connection.socket = nullptr;
		connection.exchange.reset();
		connection.requestActive = false;
	}


	static void Close(Connection& connection) {
		if (connection.socket != nullptr) {
			connection.socket->Close();
		}

		Forget(connection);
	}


	static std::string_view PathOf(std::string_view target) {
		std::size_t mark = target.find('?');
		if (mark == std::string_view::npos) {
			return target;
		}

		return HttpSlice(target, 0U, mark);
	}


	// The text of the Allow header: the method names of the mask bits, in bit order, with ", " between them.
	static std::string_view AllowText(uint8 allowMask, std::span<char> buffer) {
		std::size_t length = 0U;
		for (std::size_t methodIndex = 0U; methodIndex < HttpRouteMethodCount; methodIndex++) {
			if ((allowMask & (1U << methodIndex)) == 0U) {
				continue;
			}

			if (length > 0U) {
				buffer[length] = ',';
				buffer[length + 1U] = ' ';
				length += 2U;
			}

			for (char character : MethodNames[methodIndex]) {
				buffer[length] = character;
				length++;
			}
		}

		return std::string_view(buffer.data(), length);
	}


	Connection *FindFreeSlot() {
		for (Connection& connection : connections) {
			if (connection.socket != nullptr && !connection.socket->IsOpen()) {
				Forget(connection);
			}

			if (connection.socket == nullptr) {
				return &connection;
			}
		}

		return nullptr;
	}


	void AcceptOne(uint32 now) {
		Connection *slot = FindFreeSlot();
		if (slot == nullptr) {
			return;
		}

		Result<SocketAdapter *> accepted = listener.Accept();
		if (accepted.IsErr()) {
			return;
		}

		Attach(*slot, *accepted.Value(), now);
	}


	static void Attach(Connection& connection, SocketAdapter& socket, uint32 now) {
		connection.socket = &socket;
		connection.parser.Reset();
		connection.exchange.reset();
		connection.requestActive = false;
		connection.idleStartMs = now;
		connection.socket->SetIoTimeout(0U);
	}


	void StepConnection(Connection& connection, uint32 now) {
		if (connection.socket == nullptr) {
			return;
		}

		ReadAndFeed(connection, now);
		if (connection.socket != nullptr) {
			CheckTimeouts(connection, now);
		}
	}


	// One read of at most ReadChunkBytes. A read that ends the connection closes it; a read with no bytes does nothing.
	void ReadAndFeed(Connection& connection, uint32 now) {
		std::array<uint8, ReadChunkBytes> buffer{};
		Result<uint32> read = connection.socket->ReadByteArray(buffer.data(), ReadChunkBytes);
		if (read.IsErr()) {
			if (read.Error() != ResultStatus::timeout) {
				Close(connection);
			}

			return;
		}

		if (!connection.requestActive) {
			connection.requestActive = true;
			connection.requestStartMs = now;
		}

		std::span<const uint8> input(buffer.data(), static_cast<std::size_t>(read.Value()));
		FeedInput(connection, input, now);
	}


	// Feeds the bytes to the parser until it needs more, and handles each event it returns.
	void FeedInput(Connection& connection, std::span<const uint8> input, uint32 now) {
		std::size_t offset = 0U;
		while (connection.socket != nullptr) {
			std::size_t consumed = 0U;
			Event event = connection.parser.Feed(input.subspan(offset), consumed);
			offset += consumed;
			if (event == Event::needMore) {
				return;
			}

			if (event == Event::headComplete) {
				HandleHead(connection, offset < input.size());
			} else if (event == Event::bodyPiece) {
				if (connection.exchange) {
					connection.exchange->DeliverBody(connection.parser.BodyPiece());
				}
			} else if (event == Event::requestComplete) {
				CompleteRequest(connection, now, offset < input.size());
			} else {
				WriteGenerated(connection, connection.parser.FailureStatus(), 0U);
				Close(connection);
				return;
			}
		}
	}


	// Routes the request and runs its handler. pipelined is true when bytes follow the head in the same read; such a connection cannot be
	// taken over.
	void HandleHead(Connection& connection, bool pipelined) {
		const HttpRequestHead& head = connection.parser.Head();
		std::string_view path = PathOf(head.target);
		HttpRouteMatch match = Routes::Match(head.method, path);
		if (match.status == HttpMatchStatus::notFound) {
			WriteGenerated(connection, 404U, 0U);
			Close(connection);
			return;
		}

		if (match.status == HttpMatchStatus::methodNotAllowed) {
			WriteGenerated(connection, 405U, match.allowMask);
			Close(connection);
			return;
		}

		// A body that has not arrived yet is pipelined too: its bytes must not reach a new owner of the connection.
		connection.exchange.emplace(
			head,
			match.pattern,
			path,
			*connection.socket,
			pipelined || head.contentLength > 0U,
			Routes::KeptHeaders(),
			connection.reader);
		RunHandler(connection, match.handler);
	}


	// Runs the handler under the response deadline. A taken-over connection leaves the server. A response whose write failed, with timeout
	// or with an error, closes the connection at once. Otherwise a handler that wrote no response gets 400 when its bad-request flag is
	// set and 500 when not. A started response that is not complete closes the connection at once, and nothing more is written. A
	// response that ends the connection, because the request is not keep-alive or the body runs until the close, closes it after the
	// response.
	void RunHandler(Connection& connection, HttpHandler handler) {
		connection.exchange->SetDeadline(System::GetTick32() + responseDeadlineMs);
		handler(*connection.exchange);
		HttpExchange& exchange = *connection.exchange;
		if (exchange.TakenOver()) {
			connection.socket->SetIoTimeout(0U);
			Forget(connection);
			return;
		}

		if (exchange.ResponseFailed()) {
			Close(connection);
			return;
		}

		if (!exchange.ResponseStarted()) {
			uint16 status = exchange.BadRequest() ? 400U : 500U;
			if (exchange.Respond(status, std::string_view()) != ResultStatus::ok) {
				Close(connection);
				return;
			}
		} else if (!exchange.ResponseComplete()) {
			Close(connection);
			return;
		}

		connection.socket->SetIoTimeout(0U);
		if (exchange.ClosesAfterResponse()) {
			Close(connection);
		}
	}


	// The request is answered and the connection waits for the next request. A pipelined request in the same read is fed next.
	static void CompleteRequest(Connection& connection, uint32 now, bool morePending) {
		connection.exchange.reset();
		connection.requestActive = morePending;
		connection.requestStartMs = now;
		connection.idleStartMs = now;
	}


	// An idle connection closes without a response. A request that runs past its timeout gets 408, unless a response has started.
	void CheckTimeouts(Connection& connection, uint32 now) {
		if (!connection.requestActive) {
			if (now - connection.idleStartMs >= idleTimeoutMs) {
				Close(connection);
			}

			return;
		}

		if (now - connection.requestStartMs < requestTimeoutMs) {
			return;
		}

		if (!connection.exchange || !connection.exchange->ResponseStarted()) {
			WriteGenerated(connection, 408U, 0U);
		}

		Close(connection);
	}


	// A response the server makes itself, with no body and Connection: close. allowMask adds an Allow header when it is not 0.
	void WriteGenerated(Connection& connection, uint16 status, uint8 allowMask) {
		HttpRequestHead head;
		HttpExchange exchange(
			head,
			std::string_view(),
			std::string_view(),
			*connection.socket,
			false,
			Routes::KeptHeaders(),
			connection.reader);
		std::array<char, AllowTextBytes> allowBuffer{};
		std::string_view allow = AllowText(allowMask, allowBuffer);
		connection.socket->SetIoTimeout(WriteTimeoutMs);
		exchange.Begin(status);
		if (!allow.empty()) {
			exchange.AddHeader("Allow", allow);
		}

		exchange.StartBody(0U);
		exchange.FinishBody();
		connection.socket->SetIoTimeout(0U);
	}
};
