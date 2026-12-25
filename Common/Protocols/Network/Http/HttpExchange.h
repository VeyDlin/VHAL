#pragma once
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Http/HttpRequestParser.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <System/System.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Callback/Ref.h>
#include <Utilities/Data/TextBytes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/TextNumber/TextNumber.h>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string_view>


// The request and the response of one HTTP exchange, as a request handler sees them. The server creates one HttpExchange per request,
// passes it to the handler, and reads its state afterwards.
//
// The kept headers are given as a span of names and a captured-value function, so the class needs no template parameter and no heap.
// The function is called with an index into keptNames and returns the value of that header of the request. Callback::Ref holds a
// function object by reference, so the server passes a named lvalue that outlives the exchange. A function pointer is held by value.
//
// The writer gathers the parts of the response in writeBuffer, and writes the buffer to the connection with one write when it is full,
// when the response is complete, in WriteContinue, in TakeOver and at Flush(). A piece of the body that is at least as large as the
// buffer is written on its own, from the caller's memory. An empty buffer writes every part at once. The call order is: Begin, any number
// of AddHeader, then exactly one of StartBody, StartChunked or EndHeaders. The body calls follow: WriteBody, then FinishBody for StartBody
// and StartChunked. A call in the wrong order returns invalidParameter and writes nothing. A data refusal returns invalidData: a body
// longer than announced, a body finished short of its length, and any call after TakeOver. A write error of the connection is returned
// as it is, and the writer does not write again; the server then closes the connection. A handler that leaves its response incomplete
// may lose its last bytes: the gathered bytes are dropped with the connection.
//
// A handler may leave its answer to a step with RespondLater. The handler then writes nothing. The server reads the rest of the request
// body, and runs the step with the writer open until the step has started a response.
class HttpExchange {
private:
	// The writer's position in the response. idle: before Begin. headers: after Begin, where AddHeader and the header block ends are
	// allowed. fixedBody: after StartBody. chunkedBody: after StartChunked. noBody: after EndHeaders. complete: the body is finished.
	// takenOver: the connection belongs to the handler. deferred: RespondLater was accepted, and the handler may write nothing more.
	enum class WriterState : uint8 {
		idle,
		headers,
		fixedBody,
		chunkedBody,
		noBody,
		complete,
		takenOver,
		deferred
	};


	// The number of characters that hold the largest hexadecimal chunk size, and the largest decimal length.
	static constexpr std::size_t HexDigitCount = 2U * sizeof(std::size_t);
	static constexpr std::size_t DecimalDigitCount = 20U;

	HttpRequestHead head;
	std::string_view pattern;
	std::string_view path;
	std::string_view query;
	SocketAdapter *connection = nullptr;
	bool hasPipelinedBytes = false;
	std::span<const std::string_view> keptNames;
	Callback::Ref<bool(std::size_t, std::string_view&)> capturedValue;
	Callback::Function<void(std::span<const uint8>)> bodyReceiver;
	WriterState state = WriterState::idle;
	uint16 responseStatus = 0U;
	uint64 bodyRemaining = 0U;
	bool badRequest = false;
	// True when the body of a StartChunked response runs until the connection closes: an HTTP/1.0 request gets no chunk framing.
	bool bodyEndsWithClose = false;
	// The tick by which the response must be written, when hasDeadline is set. See SetDeadline().
	uint32 responseDeadlineTick = 0U;
	bool hasDeadline = false;
	// The result of the first write that failed, or ok. Once a write has failed, every later write returns the same result and writes nothing.
	ResultStatus failedWrite = ResultStatus::ok;
	// The deferred answer. laterRequested is set by an accepted RespondLater and never cleared. abandonedCalled is set by Abandon(), and
	// from then on the step does not run.
	bool laterRequested = false;
	bool abandonedCalled = false;
	uint32 laterWaitMs = 0U;
	Callback::Function<void(HttpExchange&)> laterStep;
	Callback::Function<void()> laterAbandoned;
	// The buffer of the parts that wait for a write, and the number of bytes of it that are gathered. An empty buffer gathers nothing.
	std::span<uint8> gatherBuffer;
	std::size_t gatheredBytes = 0U;


public:
	// requestHead is copied. pattern and requestPath are the matched pattern and the path without the query, as the server routed them.
	// pipelined is true when the request carried bytes after its head; such a connection cannot be taken over.
	HttpExchange(
		const HttpRequestHead& requestHead,
		std::string_view requestPattern,
		std::string_view requestPath,
		SocketAdapter& requestConnection,
		bool pipelined,
		std::span<const std::string_view> names,
		Callback::Ref<bool(std::size_t, std::string_view&)> captured,
		std::span<uint8> writeBuffer = {})
		: head(requestHead)
		, pattern(requestPattern)
		, path(requestPath)
		, query(QueryOf(requestHead.target))
		, connection(&requestConnection)
		, hasPipelinedBytes(pipelined)
		, keptNames(names)
		, capturedValue(captured)
		, gatherBuffer(writeBuffer)
	{
	}


	HttpRequestMethod Method() const {
		return head.method;
	}


	HttpVersion Version() const {
		return head.version;
	}


	// The request target as it was sent, with the query.
	std::string_view Target() const {
		return head.target;
	}


	std::string_view Path() const {
		return path;
	}


	// The text after the '?' of the target, or an empty view when there is none.
	std::string_view Query() const {
		return query;
	}


	std::string_view Pattern() const {
		return pattern;
	}


	// The value of a kept header. Only the names given to the constructor are kept: any other name returns false. The name compare is
	// ASCII case-insensitive.
	bool Header(std::string_view name, std::string_view& value) const {
		for (std::size_t index = 0U; index < keptNames.size(); index++) {
			if (EqualsIgnoreCase(name, keptNames[index])) {
				return capturedValue(index, value);
			}
		}

		return false;
	}


	// True when the request announced a body with a non-zero Content-Length.
	bool HasBody() const {
		return head.contentLength != 0U;
	}


	// True when the request is HTTP/1.1 with Expect: 100-continue.
	bool ExpectsContinue() const {
		return head.expectsContinue;
	}


	uint64 ContentLength() const {
		return head.contentLength;
	}


	// The value of the path parameter name of the matched pattern. The value views the path.
	bool Parameter(std::string_view name, std::string_view& value) const {
		return HttpRouteParameter(pattern, path, name, value);
	}


	// The value of the first query pair named name. A pair without '=' has an empty value. The name compare is exact.
	bool QueryValue(std::string_view name, std::string_view& value) const {
		if (query.empty()) {
			return false;
		}

		std::string_view rest = query;
		while (true) {
			std::size_t end = rest.find('&');
			std::string_view pair = HttpSlice(rest, 0U, end);
			std::size_t equals = pair.find('=');
			if (HttpSlice(pair, 0U, equals) == name) {
				value = equals == std::string_view::npos ? std::string_view() : HttpSlice(pair, equals + 1U, pair.size());
				return true;
			}

			if (end == std::string_view::npos) {
				return false;
			}

			rest.remove_prefix(end + 1U);
		}
	}


	// Reads the path parameter name as an integer. A missing parameter or a text that is not a whole integer in the options' range
	// sets the bad-request flag and returns false.
	template <typename Integer>
	bool ReadParameter(std::string_view name, Integer& value, IntegerOptions<Integer> options = {}) {
		std::string_view text;
		if (!Parameter(name, text)) {
			badRequest = true;
			return false;
		}

		return ParseValue<Integer>(text, value, options);
	}


	// Reads the query value name as an integer, with the same rules as ReadParameter.
	template <typename Integer>
	bool ReadQuery(std::string_view name, Integer& value, IntegerOptions<Integer> options = {}) {
		std::string_view text;
		if (!QueryValue(name, text)) {
			badRequest = true;
			return false;
		}

		return ParseValue<Integer>(text, value, options);
	}


	// True when a ReadParameter or ReadQuery call failed. The server answers 400 when the handler returns with the flag set and no
	// response started.
	bool BadRequest() const {
		return badRequest;
	}


	void ClearBadRequest() {
		badRequest = false;
	}


	// True once a header block has been started by Begin(). The server answers 500 or 400 only while this is false. A deferred answer
	// that has not been written yet does not count as started.
	bool ResponseStarted() const {
		return state != WriterState::idle && state != WriterState::deferred;
	}


	// Sets the tick, an absolute value of System::GetTick32(), by which the whole response must be written. Before each socket write the
	// time left is taken, and the socket's I/O timeout is set to it for that write. A write with no time left fails with timeout. Without
	// a deadline the writes use the I/O timeout that the caller set.
	void SetDeadline(uint32 deadlineTick) {
		responseDeadlineTick = deadlineTick;
		hasDeadline = true;
	}


	// True when a write of the response failed, with timeout or with a connection error. The server then closes the connection.
	bool ResponseFailed() const {
		return failedWrite != ResultStatus::ok;
	}


	// Keeps receiver for the body pieces. Without a receiver the body is discarded.
	void ReceiveBody(Callback::Function<void(std::span<const uint8>)> receiver) {
		bodyReceiver = receiver;
	}


	// Leaves the answer to step, which the server runs once the request body is complete, and again once per server step while it has
	// not started a response. The handler writes nothing, and calls RespondLater as its last call. step writes the whole response in the
	// run that starts it; a response that is not complete when step returns closes the connection. abandoned runs once when the request
	// ends without an answer from step: a read error, a close by the client, a timeout, the upload limit, a failed write
	// of 100 Continue, the wait limit, a bad-request flag that a run of step leaves set, or a slot that the server finds closed. waitMs is
	// that wait limit, in milliseconds from the end of the body; 0 takes the response deadline of the server. A handler that can take only
	// so much of the body checks ContentLength() before it calls this.
	// A callable may capture only pointers to objects that outlive the request, such as static objects: the locals of the handler are
	// gone when it returns.
	// Returns invalidParameter after Begin, after TakeOver, when RespondLater was already accepted, and for an empty step.
	ResultStatus RespondLater(
		Callback::Function<void(HttpExchange&)> step,
		Callback::Function<void()> abandoned = {},
		uint32 waitMs = 0U)
	{
		if (state != WriterState::idle || laterRequested || !step) {
			return ResultStatus::invalidParameter;
		}

		laterRequested = true;
		laterStep = step;
		laterAbandoned = abandoned;
		laterWaitMs = waitMs;
		state = WriterState::deferred;
		return ResultStatus::ok;
	}


	// For the server only: hands one piece of the request body to the receiver, or drops it when there is none.
	void DeliverBody(std::span<const uint8> piece) const {
		if (bodyReceiver) {
			bodyReceiver(piece);
		}
	}


	// For the server only: true once RespondLater has been accepted.
	bool LaterRequested() const {
		return laterRequested;
	}


	// For the server only: the wait limit of RespondLater, in milliseconds. 0 means the response deadline.
	uint32 LaterWaitMs() const {
		return laterWaitMs;
	}


	// For the server only: runs the step with the writer open. Nothing runs once abandoned has been called or a response has started.
	void RunLater() {
		if (!laterRequested || abandonedCalled || ResponseStarted()) {
			return;
		}

		state = WriterState::idle;
		laterStep(*this);
	}


	// For the server only: calls the abandoned callback once, before the server answers a request that ends without an answer from step,
	// or closes it. Nothing is called after a response has started, or when RespondLater was not accepted.
	void Abandon() {
		if (!laterRequested || abandonedCalled || ResponseStarted()) {
			return;
		}

		abandonedCalled = true;
		if (laterAbandoned) {
			laterAbandoned();
		}
	}


	// For the server only: writes the interim response 100 Continue, and flushes it. The writer state does not change.
	ResultStatus WriteContinue() {
		ResultStatus result = WriteTexts({ "HTTP/1.1 100 Continue\r\n\r\n" });
		if (result != ResultStatus::ok) {
			return result;
		}

		return FlushGathered();
	}


	// For the server only: the response closes the connection, because the bytes that followed the request are dropped.
	void ForceClose() {
		head.keepAlive = false;
	}


	// Writes the status line. The version is the request's version. A status without a reason phrase is refused.
	ResultStatus Begin(uint16 status) {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::idle) {
			return ResultStatus::invalidParameter;
		}

		std::string_view reason = ReasonPhrase(status);
		if (reason.empty()) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::headers;
		responseStatus = status;
		char code[3] = {};
		code[0] = static_cast<char>('0' + status / 100U);
		code[1] = static_cast<char>('0' + (status / 10U) % 10U);
		code[2] = static_cast<char>('0' + status % 10U);
		std::string_view version = head.version == HttpVersion::Http10 ? "HTTP/1.0 " : "HTTP/1.1 ";
		return WriteTexts({ version, std::string_view(code, 3U), " ", reason, "\r\n" });
	}


	// Begin for a status that the reason table does not hold: the caller gives the reason phrase. The phrase must not hold CR, LF or NUL.
	// The WebSocket route answers 426 and 503 this way. The status must be three digits; the other checks are those of Begin.
	ResultStatus BeginWithReason(uint16 status, std::string_view reason) {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::idle) {
			return ResultStatus::invalidParameter;
		}

		if (status < 100U || status > 999U || reason.empty() || HasForbiddenCharacter(reason)) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::headers;
		responseStatus = status;
		char code[3] = {};
		code[0] = static_cast<char>('0' + status / 100U);
		code[1] = static_cast<char>('0' + (status / 10U) % 10U);
		code[2] = static_cast<char>('0' + status % 10U);
		std::string_view version = head.version == HttpVersion::Http10 ? "HTTP/1.0 " : "HTTP/1.1 ";
		return WriteTexts({ version, std::string_view(code, 3U), " ", reason, "\r\n" });
	}


	// Writes one header line. The name must not be empty, and neither the name nor the value may hold CR, LF or NUL.
	ResultStatus AddHeader(std::string_view name, std::string_view value) {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers) {
			return ResultStatus::invalidParameter;
		}

		if (name.empty() || HasForbiddenCharacter(name) || HasForbiddenCharacter(value)) {
			return ResultStatus::invalidParameter;
		}

		return WriteTexts({ name, ": ", value, "\r\n" });
	}


	// Ends the header block with Content-Length, and the Connection header of the request. The body is then written with WriteBody and
	// must be exactly contentLength bytes before FinishBody. A 1xx or a 204 has no body and must not carry a Content-Length (RFC 9110 section
	// 8.6): with a contentLength of zero the header is left out, and any other length is refused with invalidParameter.
	ResultStatus StartBody(uint64 contentLength) {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers) {
			return ResultStatus::invalidParameter;
		}

		bool bodyForbidden = StatusForbidsBody();
		if (bodyForbidden && contentLength != 0U) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::fixedBody;
		bodyRemaining = contentLength;
		if (bodyForbidden) {
			return WriteTexts({ ConnectionLine(), "\r\n" });
		}

		char digits[DecimalDigitCount] = {};
		return WriteTexts({ "Content-Length: ", FormatDecimal(contentLength, digits), "\r\n", ConnectionLine(), "\r\n" });
	}


	// Ends the header block for a body of unknown length. An HTTP/1.1 request gets Transfer-Encoding: chunked, and each WriteBody piece is one
	// chunk. An HTTP/1.0 request cannot read chunks: it gets Connection: close instead, the body is written raw, and the body ends when the
	// connection closes. A 1xx and a 204 have no body: invalidParameter.
	ResultStatus StartChunked() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers || StatusForbidsBody()) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::chunkedBody;
		if (head.version == HttpVersion::Http10) {
			bodyEndsWithClose = true;
			return WriteTexts({ "Connection: close\r\n", "\r\n" });
		}

		return WriteTexts({ "Transfer-Encoding: chunked\r\n", ConnectionLine(), "\r\n" });
	}


	// Ends the header block with no framing header and no Connection header, and flushes the head. Used for 101 and for responses without a
	// body.
	ResultStatus EndHeaders() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::noBody;
		ResultStatus result = WriteTexts({ "\r\n" });
		if (result != ResultStatus::ok) {
			return result;
		}

		return FlushGathered();
	}


	// Writes body bytes: raw after StartBody, one chunk after StartChunked, and nothing for a HEAD request. An empty piece writes nothing.
	// A piece that makes the body longer than its Content-Length is refused.
	ResultStatus WriteBody(std::span<const uint8> piece) {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state == WriterState::fixedBody) {
			if (static_cast<uint64>(piece.size()) > bodyRemaining) {
				return ResultStatus::invalidParameter;
			}

			bodyRemaining -= static_cast<uint64>(piece.size());
			if (IsHead()) {
				return ResultStatus::ok;
			}

			return WriteBytes(piece);
		}

		if (state == WriterState::chunkedBody) {
			if (IsHead() || piece.empty()) {
				return ResultStatus::ok;
			}

			if (bodyEndsWithClose) {
				return WriteBytes(piece);
			}

			return WriteChunk(piece);
		}

		if (state == WriterState::noBody && piece.empty()) {
			return ResultStatus::ok;
		}

		return ResultStatus::invalidParameter;
	}


	// Ends the body: the last chunk after StartChunked, nothing after StartBody. A StartBody body that is not complete is refused. The
	// response is complete after this call, and its gathered bytes are written.
	ResultStatus FinishBody() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state == WriterState::fixedBody) {
			if (bodyRemaining != 0U) {
				return ResultStatus::invalidData;
			}

			state = WriterState::complete;
			return FlushGathered();
		}

		if (state == WriterState::chunkedBody) {
			state = WriterState::complete;
			ResultStatus result = (IsHead() || bodyEndsWithClose) ? ResultStatus::ok : WriteTexts({ "0\r\n\r\n" });
			if (result != ResultStatus::ok) {
				return result;
			}

			return FlushGathered();
		}

		return ResultStatus::invalidParameter;
	}


	// Writes the gathered bytes now, for a handler that streams within one call. Returns ok when nothing is gathered. Once a write has
	// failed, it returns that first error, and so does every later call. Invalid after TakeOver.
	ResultStatus Flush() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		return FlushGathered();
	}


	// Begin, StartBody, WriteBody and FinishBody in one call. The length is the size of body.
	ResultStatus Respond(uint16 status, std::span<const uint8> body) {
		ResultStatus result = Begin(status);
		if (result != ResultStatus::ok) {
			return result;
		}

		result = StartBody(static_cast<uint64>(body.size()));
		if (result != ResultStatus::ok) {
			return result;
		}

		result = WriteBody(body);
		if (result != ResultStatus::ok) {
			return result;
		}

		return FinishBody();
	}


	// Respond(status) sends a response with an empty body, as Respond(204U) does.
	ResultStatus Respond(uint16 status, std::string_view body = std::string_view()) {
		return Respond(status, AsBytes(body));
	}


	// True when TakeOver() is not refused for the bytes of the request: it carried no bytes after its head and no body. A handler that
	// must answer before it writes a 101 asks this first.
	bool CanTakeOver() const {
		return !hasPipelinedBytes;
	}


	// Hands the connection to the handler. Valid only after EndHeaders, which is a 101 or any response without a body. The gathered bytes
	// are written first: when that write fails, the call returns its error and the writer stays open. A request that carried bytes after
	// its head cannot be taken over: the call returns invalidData and the writer stays open.
	ResultStatus TakeOver() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::noBody) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus flushed = FlushGathered();
		if (flushed != ResultStatus::ok) {
			return flushed;
		}

		if (hasPipelinedBytes) {
			return ResultStatus::invalidData;
		}

		state = WriterState::takenOver;
		return ResultStatus::ok;
	}


	bool TakenOver() const {
		return state == WriterState::takenOver;
	}


	// True when the connection must close after the response: the request is not keep-alive, or the body runs until the close.
	bool ClosesAfterResponse() const {
		return !head.keepAlive || bodyEndsWithClose;
	}


	// True when the response is finished. A taken-over connection counts as finished. Otherwise the header block must have ended, and then
	// the body must be finished: a fixed body has written its length, a chunked body has written its last chunk, or the response has no
	// body. A response has no body when it is a HEAD response, a 1xx other than 101, a 204 or a 304. A 101 is finished only by a takeover.
	bool ResponseComplete() const {
		if (state == WriterState::takenOver || state == WriterState::complete) {
			return true;
		}

		if (state == WriterState::noBody) {
			if (responseStatus == 101U) {
				return false;
			}

			return IsHead() || StatusForbidsBody() || responseStatus == 304U;
		}

		if (state == WriterState::fixedBody) {
			return bodyRemaining == 0U || IsHead();
		}

		if (state == WriterState::chunkedBody) {
			return IsHead();
		}

		return false;
	}


	// The connection of the request. It stays valid for the life of the connection, also after TakeOver.
	SocketAdapter& Socket() const {
		return *connection;
	}


private:
	// True when the status of this response is a 1xx or a 204: it has no body, no Content-Length and no Transfer-Encoding (RFC 9110 section 8.6,
	// RFC 9112 section 6.1).
	bool StatusForbidsBody() const {
		return responseStatus < 200U || responseStatus == 204U;
	}


	// The text after the first '?' of target, or an empty view.
	static std::string_view QueryOf(std::string_view target) {
		std::size_t mark = target.find('?');
		if (mark == std::string_view::npos) {
			return std::string_view();
		}

		return HttpSlice(target, mark + 1U, target.size());
	}


	// The reason phrase of a status. An empty view is returned for a status that has no entry.
	static std::string_view ReasonPhrase(uint16 status) {
		switch (status) {
			case 100U:
				return "Continue";
			case 101U:
				return "Switching Protocols";
			case 200U:
				return "OK";
			case 201U:
				return "Created";
			case 204U:
				return "No Content";
			case 304U:
				return "Not Modified";
			case 400U:
				return "Bad Request";
			case 404U:
				return "Not Found";
			case 405U:
				return "Method Not Allowed";
			case 408U:
				return "Request Timeout";
			case 414U:
				return "URI Too Long";
			case 431U:
				return "Request Header Fields Too Large";
			case 500U:
				return "Internal Server Error";
			case 501U:
				return "Not Implemented";
			case 505U:
				return "HTTP Version Not Supported";
			default:
				return "";
		}
	}


	// The Connection header a response needs: close for a request that is not keep-alive, keep-alive for an HTTP/1.0 request that is.
	// An HTTP/1.1 keep-alive request needs none.
	std::string_view ConnectionLine() const {
		if (!head.keepAlive) {
			return "Connection: close\r\n";
		}

		if (head.version == HttpVersion::Http10) {
			return "Connection: keep-alive\r\n";
		}

		return "";
	}


	bool IsHead() const {
		return head.method == HttpRequestMethod::Head;
	}


	// Parses the text as an integer. A text that is not a whole integer in range sets the bad-request flag.
	template <typename Integer>
	bool ParseValue(std::string_view text, Integer& value, IntegerOptions<Integer> options) {
		NumberResult<Integer> result = ParseInteger<Integer>(text, options);
		if (!result.IsOk() || result.endPosition != text.size()) {
			badRequest = true;
			return false;
		}

		value = result.value;
		return true;
	}


	// The decimal digits of value, written at the end of buffer. The view is into buffer.
	static std::string_view FormatDecimal(uint64 value, std::span<char> buffer) {
		std::size_t start = buffer.size();
		do {
			start--;
			buffer[start] = static_cast<char>('0' + value % 10U);
			value /= 10U;
		} while (value != 0U);
		return std::string_view(buffer.data() + start, buffer.size() - start);
	}


	// The lowercase hexadecimal digits of value, written at the end of buffer. The view is into buffer.
	static std::string_view FormatHex(std::size_t value, std::span<char> buffer) {
		std::size_t start = buffer.size();
		do {
			start--;
			std::size_t digit = value % 16U;
			buffer[start] = digit < 10U ? static_cast<char>('0' + digit) : static_cast<char>('a' + digit - 10U);
			value /= 16U;
		} while (value != 0U);
		return std::string_view(buffer.data() + start, buffer.size() - start);
	}


	static bool HasForbiddenCharacter(std::string_view text) {
		for (char character : text) {
			if (character == '\r' || character == '\n' || character == '\0') {
				return true;
			}
		}

		return false;
	}


	static char ToLower(char character) {
		if (character >= 'A' && character <= 'Z') {
			return static_cast<char>(character - 'A' + 'a');
		}

		return character;
	}


	static bool EqualsIgnoreCase(std::string_view left, std::string_view right) {
		if (left.size() != right.size()) {
			return false;
		}

		for (std::size_t index = 0U; index < left.size(); index++) {
			if (ToLower(left[index]) != ToLower(right[index])) {
				return false;
			}
		}

		return true;
	}


	// Gathers the bytes when they fit into the free room of the buffer. A piece of the buffer's size or more is written on its own, after the
	// gathered bytes. A smaller piece fills the buffer, which is then written, and the rest of the piece is gathered: a body that comes in small
	// pieces goes out in writes of the whole buffer. An empty buffer writes the bytes at once.
	ResultStatus WriteBytes(std::span<const uint8> bytes) {
		if (bytes.empty()) {
			return ResultStatus::ok;
		}

		if (failedWrite != ResultStatus::ok) {
			return failedWrite;
		}

		std::size_t room = gatherBuffer.size() - gatheredBytes;
		if (bytes.size() > room) {
			bool alone = bytes.size() >= gatherBuffer.size();
			if (!alone) {
				Gather(bytes.first(room));
				bytes = bytes.subspan(room);
			}

			ResultStatus flushed = FlushGathered();
			if (flushed != ResultStatus::ok) {
				return flushed;
			}

			if (alone) {
				return SendBytes(bytes);
			}
		}

		Gather(bytes);
		return ResultStatus::ok;
	}


	// Copies the bytes to the end of the gathered bytes. The caller checks that they fit.
	void Gather(std::span<const uint8> bytes) {
		for (std::size_t index = 0U; index < bytes.size(); index++) {
			gatherBuffer[gatheredBytes + index] = bytes[index];
		}

		gatheredBytes += bytes.size();
	}


	// Writes the gathered bytes with one write, and empties the buffer whatever the result is. With nothing gathered it returns the first
	// error of the connection, or ok.
	ResultStatus FlushGathered() {
		if (gatheredBytes == 0U) {
			return failedWrite;
		}

		std::size_t count = gatheredBytes;
		gatheredBytes = 0U;
		return SendBytes(gatherBuffer.first(count));
	}


	// Writes the bytes with the time left before the deadline as the I/O timeout. The difference of two ticks is taken in uint32, so it
	// is right across the wrap of the tick. A deadline that has passed gives either zero, or a difference whose top bit is set, which is
	// negative when read as int32. The deadline is never more than 2^31 ms ahead, so the signed reading is exact.
	ResultStatus SendBytes(std::span<const uint8> bytes) {
		if (hasDeadline) {
			uint32 remainingMs = responseDeadlineTick - System::GetTick32();
			if (static_cast<int32>(remainingMs) <= 0) {
				failedWrite = ResultStatus::timeout;
				return failedWrite;
			}

			connection->SetIoTimeout(remainingMs);
		}

		ResultStatus result = connection->WriteByteArray(bytes.data(), static_cast<uint32>(bytes.size()));
		if (result != ResultStatus::ok) {
			failedWrite = result;
		}

		return result;
	}


	// Writes the texts in order and stops at the first error.
	ResultStatus WriteTexts(std::initializer_list<std::string_view> texts) {
		for (std::string_view text : texts) {
			std::span<const uint8> bytes = AsBytes(text);
			ResultStatus result = WriteBytes(bytes);
			if (result != ResultStatus::ok) {
				return result;
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus WriteChunk(std::span<const uint8> piece) {
		char digits[HexDigitCount] = {};
		ResultStatus result = WriteTexts({ FormatHex(piece.size(), digits), "\r\n" });
		if (result != ResultStatus::ok) {
			return result;
		}

		result = WriteBytes(piece);
		if (result != ResultStatus::ok) {
			return result;
		}

		return WriteTexts({ "\r\n" });
	}
};
