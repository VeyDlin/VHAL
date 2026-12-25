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
// wait. The parts of a response are gathered in one buffer of WriteBufferBytes that the server owns, so a small response goes out in one
// write. A handler that leaves its response incomplete may lose its last bytes. Every slot, parser and buffer is part of the object: the
// server uses no heap.
//
// A handler may leave its answer to a step (HttpExchange::RespondLater). The server then reads the request body, with its request timeout
// restarted by each piece, and runs the step once the body is complete. The upload limit (SetUploadTimeoutMs) runs from the first byte of
// such a request to its last body byte, and no piece restarts it. While the step has not answered, the server reads nothing from that
// connection. A run of the step that leaves the bad-request flag set gets 400 at once, and the wait limit gets 500. Every end of a request
// without an answer from the step calls the abandoned callback once, before the server's answer or the close. Bytes that follow the
// request in the same read are parsed when the step answers in its first run. Otherwise they are dropped, and the connection closes
// after the response.
// WriteBufferBytes is the size of the gathering buffer of the responses. 0 writes every part of a response at once, and then the
// buffer takes no memory.
template <typename Routes, uint8 MaxConnections, std::size_t LineBytes, std::size_t CaptureBytes, std::size_t WriteBufferBytes = 256U>
class HttpServer {
	static_assert(MaxConnections > 0, "HttpServer needs at least one connection slot");
	static_assert(LineBytes > 0U, "HttpServer needs a line limit above zero");
	static_assert(CaptureBytes > 0U, "HttpServer needs a capture limit above zero");


private:
	using Parser = HttpRequestParser<LineBytes, CaptureBytes>;
	using Event = typename Parser::Event;


	// The largest read of one step, in bytes.
	static constexpr uint32 ReadChunkBytes = 128U;


	// The response deadline before SetResponseDeadlineMs() is called, in milliseconds.
	static constexpr uint32 DefaultResponseDeadlineMs = 2000U;

	// The idle and the request timeouts before SetTimeouts() is called.
	static constexpr uint32 DefaultTimeoutMs = 5000U;

	// The total limit of a request upload with a deferred answer, before SetUploadTimeoutMs() is called, in milliseconds.
	static constexpr uint32 DefaultUploadTimeoutMs = 120000U;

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
		// True when the request is complete and its step has not answered: no read is made, and the wait limit runs from waitStartMs.
		bool awaitingStep = false;
		uint32 idleStartMs = 0U;
		// The tick of the last start of the request timeout: the first byte, and each piece of a deferred body.
		uint32 requestStartMs = 0U;
		// The tick of the first byte of the request. A piece does not move it, so the upload limit runs from it.
		uint32 firstByteMs = 0U;
		uint32 waitStartMs = 0U;
	};


	SocketListenerAdapter& listener;
	// The gathering buffer of every exchange. A handler and each run of a deferred step run one at a time, so one buffer serves all.
	[[no_unique_address]] std::array<uint8, WriteBufferBytes> writeBuffer;
	std::array<Connection, MaxConnections> connections;
	uint32 idleTimeoutMs = DefaultTimeoutMs;
	uint32 requestTimeoutMs = DefaultTimeoutMs;
	uint32 responseDeadlineMs = DefaultResponseDeadlineMs;
	uint32 uploadTimeoutMs = DefaultUploadTimeoutMs;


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


	// The time from the first byte of a request with a deferred answer to its last body byte, in milliseconds. No piece restarts it: past
	// it the server answers 408, calls the abandoned callback and closes. A piece that arrives in the same Process() call in which the
	// limit passes does not save the request. The limit does not apply to a request without a deferred answer, nor to the wait for
	// the step. A limit of 0 is not a way to switch the limit off: a deferred request whose body is not complete when its head is read
	// gets 408 at the next Process() call.
	void SetUploadTimeoutMs(uint32 uploadMs) {
		uploadTimeoutMs = uploadMs;
	}


	// Accepts at most one connection while a slot is free, then steps every open connection once. Returns true when it did something: it took a
	// connection or bytes, gave an answer that was waited for, or closed a connection. More may be left then, since a step reads at most
	// ReadChunkBytes, so a loop that sleeps between its calls sleeps only after a call that returned false.
	bool Process() {
		uint32 now = System::GetTick32();
		bool progress = AcceptOne(now);
		for (Connection& connection : connections) {
			if (StepConnection(connection, now)) {
				progress = true;
			}
		}

		return progress;
	}


private:
	// Runs the abandoned callback of the request in the connection when it is deferred and has no answer. The callback runs once, so a
	// later call does nothing.
	static void AbandonRequest(Connection& connection) {
		if (connection.exchange) {
			connection.exchange->Abandon();
		}
	}


	// Frees the slot. A deferred request that has not been answered calls its abandoned callback first, once.
	static void Forget(Connection& connection) {
		AbandonRequest(connection);
		connection.socket = nullptr;
		connection.exchange.reset();
		connection.requestActive = false;
		connection.awaitingStep = false;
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


	// Returns true when a connection was taken.
	bool AcceptOne(uint32 now) {
		Connection *slot = FindFreeSlot();
		if (slot == nullptr) {
			return false;
		}

		Result<SocketAdapter *> accepted = listener.Accept();
		if (accepted.IsErr()) {
			return false;
		}

		Attach(*slot, *accepted.Value(), now);
		return true;
	}


	static void Attach(Connection& connection, SocketAdapter& socket, uint32 now) {
		connection.socket = &socket;
		connection.parser.Reset();
		connection.exchange.reset();
		connection.requestActive = false;
		connection.awaitingStep = false;
		connection.idleStartMs = now;
		connection.socket->SetIoTimeout(0U);
	}


	// Returns true when the connection took bytes, got its answer or was closed.
	bool StepConnection(Connection& connection, uint32 now) {
		if (connection.socket == nullptr) {
			return false;
		}

		if (connection.awaitingStep) {
			return WaitForStep(connection, now);
		}

		// The upload limit is checked before the read: a piece read in the round in which the limit passes does not save the request.
		if (UploadLimitPassed(connection, now)) {
			TimeOut(connection);
			return true;
		}

		bool progress = ReadAndFeed(connection, now);
		if (connection.socket != nullptr && !connection.awaitingStep && CheckTimeouts(connection, now)) {
			progress = true;
		}

		return progress;
	}


	// One read of at most ReadChunkBytes. A read that ends the connection closes it; a read with no bytes does nothing and returns false.
	bool ReadAndFeed(Connection& connection, uint32 now) {
		std::array<uint8, ReadChunkBytes> buffer{};
		Result<uint32> read = connection.socket->ReadByteArray(buffer.data(), ReadChunkBytes);
		if (read.IsErr()) {
			if (read.Error() == ResultStatus::timeout) {
				return false;
			}

			Close(connection);
			return true;
		}

		if (!connection.requestActive) {
			connection.requestActive = true;
			connection.requestStartMs = now;
			connection.firstByteMs = now;
		}

		std::span<const uint8> input(buffer.data(), static_cast<std::size_t>(read.Value()));
		FeedInput(connection, input, now);
		return true;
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
					// A deferred request's timeout restarts with each piece of its body.
					if (connection.exchange->LaterRequested()) {
						connection.requestStartMs = now;
					}
				}
			} else if (event == Event::requestComplete) {
				if (connection.exchange && connection.exchange->LaterRequested()) {
					if (!CompleteLater(connection, now, offset < input.size())) {
						return;
					}
				} else {
					CompleteRequest(connection, now, offset < input.size());
				}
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
			connection.reader,
			std::span<uint8>(writeBuffer));
		RunHandler(connection, match.handler, pipelined);
	}


	// Runs the handler under the response deadline. A handler that asked for a later answer hands over to StartLater. Otherwise a handler
	// that wrote no response gets 400 when its bad-request flag is set and 500 when not, and the response is finished as FinishResponse
	// says. bytesFollowHead is true when body bytes or the next request arrived in the same read as the head.
	void RunHandler(Connection& connection, HttpHandler handler, bool bytesFollowHead) {
		connection.exchange->SetDeadline(System::GetTick32() + responseDeadlineMs);
		handler(*connection.exchange);
		HttpExchange& exchange = *connection.exchange;
		if (exchange.LaterRequested()) {
			StartLater(connection, bytesFollowHead);
			return;
		}

		if (!exchange.ResponseStarted()) {
			uint16 status = exchange.BadRequest() ? 400U : 500U;
			exchange.Respond(status, std::string_view());
		}

		FinishResponse(connection);
	}


	// The response of a handler or a step has had its last write. A taken-over connection leaves the server. A response whose write failed,
	// with timeout or with an error, or that is not complete, closes the connection at once. A response that ends the connection, because
	// the request is not keep-alive or the body runs until the close, closes it after the response.
	void FinishResponse(Connection& connection) {
		HttpExchange& exchange = *connection.exchange;
		if (exchange.TakenOver()) {
			connection.socket->SetIoTimeout(0U);
			Forget(connection);
			return;
		}

		// A complete response may have no FinishBody call, such as a HEAD response or a body of length 0: its gathered bytes are written
		// here. A failed flush is kept by the writer, and the checks below close the connection for it.
		bool complete = exchange.ResponseComplete();
		if (complete) {
			static_cast<void>(exchange.Flush());
		}

		if (exchange.ResponseFailed() || !complete) {
			Close(connection);
			return;
		}

		connection.socket->SetIoTimeout(0U);
		if (exchange.ClosesAfterResponse()) {
			Close(connection);
		}
	}


	// The handler asked for a later answer. An HTTP/1.1 request that expects 100 Continue gets it now, when no body byte has arrived yet
	// in the same read. A failed write closes the connection. The request then waits for the rest of its body.
	void StartLater(Connection& connection, bool bytesFollowHead) {
		HttpExchange& exchange = *connection.exchange;
		if (exchange.ExpectsContinue() && exchange.HasBody() && !bytesFollowHead) {
			if (exchange.WriteContinue() != ResultStatus::ok) {
				Close(connection);
				return;
			}

			connection.socket->SetIoTimeout(0U);
		}
	}


	// The request is complete and its handler asked for a later answer: the wait starts and the step runs at once. When the step answers,
	// the connection goes on as after a handler, and the bytes that follow are fed. Otherwise the connection waits, and the bytes that
	// follow are dropped, with the connection closing after the response. Returns true when feeding may go on.
	bool CompleteLater(Connection& connection, uint32 now, bool morePending) {
		connection.requestActive = false;
		connection.awaitingStep = true;
		connection.waitStartMs = now;
		if (!StepOnce(connection)) {
			if (morePending) {
				connection.exchange->ForceClose();
			}

			return false;
		}

		if (connection.socket == nullptr) {
			return false;
		}

		CompleteRequest(connection, now, morePending);
		return true;
	}


	// One run of the step under the response deadline. A run that leaves the bad-request flag set and no response started answers 400 at
	// once. Returns true when a response has been started and finished, by the step or by that 400. Returns false when the step has not
	// answered yet.
	bool StepOnce(Connection& connection) {
		HttpExchange& exchange = *connection.exchange;
		exchange.SetDeadline(System::GetTick32() + responseDeadlineMs);
		exchange.RunLater();
		if (!exchange.ResponseStarted() && exchange.BadRequest()) {
			AnswerWithoutStep(connection, 400U);
			return true;
		}

		if (!exchange.ResponseStarted()) {
			return false;
		}

		FinishResponse(connection);
		return true;
	}


	// A deferred request whose step has not answered: the step runs again. When the wait limit has passed, the server answers 500 through
	// AnswerWithoutStep. A request that ends this way goes on to the next request when the connection is kept alive. Returns false while the
	// step has not answered.
	bool WaitForStep(Connection& connection, uint32 now) {
		if (!StepOnce(connection)) {
			uint32 limitMs = connection.exchange->LaterWaitMs();
			if (limitMs == 0U) {
				limitMs = responseDeadlineMs;
			}

			if (now - connection.waitStartMs < limitMs) {
				return false;
			}

			AnswerWithoutStep(connection, 500U);
		}

		if (connection.socket != nullptr) {
			CompleteRequest(connection, now, false);
		}

		return true;
	}


	// The deferred step's answer that the server writes in place of the step: the abandoned callback runs first, then the status, and the
	// response is finished as FinishResponse says.
	void AnswerWithoutStep(Connection& connection, uint16 status) {
		connection.exchange->Abandon();
		connection.exchange->SetDeadline(System::GetTick32() + responseDeadlineMs);
		connection.exchange->Respond(status, std::string_view());
		FinishResponse(connection);
	}


	// The request is answered and the connection waits for the next request. A pipelined request in the same read is fed next.
	static void CompleteRequest(Connection& connection, uint32 now, bool morePending) {
		connection.exchange.reset();
		connection.requestActive = morePending;
		connection.awaitingStep = false;
		connection.requestStartMs = now;
		connection.firstByteMs = now;
		connection.idleStartMs = now;
	}


	// True when a request with a deferred answer has run past the upload limit since its first byte. Other requests have no upload limit.
	bool UploadLimitPassed(const Connection& connection, uint32 now) const {
		if (!connection.requestActive || !connection.exchange || !connection.exchange->LaterRequested()) {
			return false;
		}

		return now - connection.firstByteMs >= uploadTimeoutMs;
	}


	// A request that is over its limit gets 408, unless a response has started, and the connection closes. The abandoned callback of a
	// deferred request that has no answer runs before the 408 is written.
	void TimeOut(Connection& connection) {
		AbandonRequest(connection);
		if (!connection.exchange || !connection.exchange->ResponseStarted()) {
			WriteGenerated(connection, 408U, 0U);
		}

		Close(connection);
	}


	// An idle connection closes without a response. A request that runs past its timeout gets 408, unless a response has started. Returns true
	// when the connection was closed.
	bool CheckTimeouts(Connection& connection, uint32 now) {
		if (!connection.requestActive) {
			if (now - connection.idleStartMs < idleTimeoutMs) {
				return false;
			}

			Close(connection);
			return true;
		}

		if (now - connection.requestStartMs < requestTimeoutMs) {
			return false;
		}

		TimeOut(connection);
		return true;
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
			connection.reader,
			std::span<uint8>(writeBuffer));
		std::array<char, AllowTextBytes> allowBuffer{};
		std::string_view allow = AllowText(allowMask, allowBuffer);
		exchange.SetDeadline(System::GetTick32() + responseDeadlineMs);
		exchange.Begin(status);
		if (!allow.empty()) {
			exchange.AddHeader("Allow", allow);
		}

		exchange.StartBody(0U);
		exchange.FinishBody();
		connection.socket->SetIoTimeout(0U);
	}
};
