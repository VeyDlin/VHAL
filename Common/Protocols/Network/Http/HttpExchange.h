#pragma once
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Http/HttpRequestParser.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Callback/Ref.h>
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
// The writer writes straight to the connection. Its call order is: Begin, any number of AddHeader, then exactly one of StartBody,
// StartChunked or EndHeaders. The body calls follow: WriteBody, then FinishBody for StartBody and StartChunked. A call in the wrong
// order returns invalidParameter and writes nothing. A data refusal returns invalidData: a body longer than announced, a body
// finished short of its length, and any call after TakeOver. A write error of the connection is returned as it is; the server then
// closes the connection, so the writer does not write again.
class HttpExchange {
private:
	// The writer's position in the response. idle: before Begin. headers: after Begin, where AddHeader and the header block ends are
	// allowed. fixedBody: after StartBody. chunkedBody: after StartChunked. noBody: after EndHeaders. complete: the body is finished.
	// takenOver: the connection belongs to the handler.
	enum class WriterState : uint8 {
		idle,
		headers,
		fixedBody,
		chunkedBody,
		noBody,
		complete,
		takenOver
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
	uint64 bodyRemaining = 0U;
	bool badRequest = false;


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
		Callback::Ref<bool(std::size_t, std::string_view&)> captured)
		: head(requestHead)
		, pattern(requestPattern)
		, path(requestPath)
		, query(QueryOf(requestHead.target))
		, connection(&requestConnection)
		, hasPipelinedBytes(pipelined)
		, keptNames(names)
		, capturedValue(captured)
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
			std::string_view pair = rest.substr(0U, end);
			std::size_t equals = pair.find('=');
			if (pair.substr(0U, equals) == name) {
				value = equals == std::string_view::npos ? std::string_view() : pair.substr(equals + 1U);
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


	// True once a header block has been started by Begin(). The server answers 500 or 400 only while this is false.
	bool ResponseStarted() const {
		return state != WriterState::idle;
	}


	// Keeps receiver for the body pieces. Without a receiver the body is discarded.
	void ReceiveBody(Callback::Function<void(std::span<const uint8>)> receiver) {
		bodyReceiver = receiver;
	}


	// For the server only: hands one piece of the request body to the receiver, or drops it when there is none.
	void DeliverBody(std::span<const uint8> piece) const {
		if (bodyReceiver) {
			bodyReceiver(piece);
		}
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
	// must be exactly contentLength bytes before FinishBody.
	ResultStatus StartBody(uint64 contentLength) {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::fixedBody;
		bodyRemaining = contentLength;
		char digits[DecimalDigitCount] = {};
		return WriteTexts({ "Content-Length: ", FormatDecimal(contentLength, digits), "\r\n", ConnectionLine(), "\r\n" });
	}


	// Ends the header block with Transfer-Encoding: chunked, and the Connection header of the request. Each WriteBody piece is one chunk.
	ResultStatus StartChunked() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::chunkedBody;
		return WriteTexts({ "Transfer-Encoding: chunked\r\n", ConnectionLine(), "\r\n" });
	}


	// Ends the header block with no framing header and no Connection header. Used for 101 and for responses without a body.
	ResultStatus EndHeaders() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::headers) {
			return ResultStatus::invalidParameter;
		}

		state = WriterState::noBody;
		return WriteTexts({ "\r\n" });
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

			return WriteChunk(piece);
		}

		if (state == WriterState::noBody && piece.empty()) {
			return ResultStatus::ok;
		}

		return ResultStatus::invalidParameter;
	}


	// Ends the body: the last chunk after StartChunked, nothing after StartBody. A StartBody body that is not complete is refused.
	ResultStatus FinishBody() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state == WriterState::fixedBody) {
			if (bodyRemaining != 0U) {
				return ResultStatus::invalidData;
			}

			state = WriterState::complete;
			return ResultStatus::ok;
		}

		if (state == WriterState::chunkedBody) {
			state = WriterState::complete;
			if (IsHead()) {
				return ResultStatus::ok;
			}

			return WriteTexts({ "0\r\n\r\n" });
		}

		return ResultStatus::invalidParameter;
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


	ResultStatus Respond(uint16 status, std::string_view body) {
		return Respond(status, std::span<const uint8>(reinterpret_cast<const uint8 *>(body.data()), body.size()));
	}


	// Hands the connection to the handler. Valid only after EndHeaders, which is a 101 or any response without a body. A request that
	// carried bytes after its head cannot be taken over: the call returns invalidData and the writer stays open.
	ResultStatus TakeOver() {
		if (state == WriterState::takenOver) {
			return ResultStatus::invalidData;
		}

		if (state != WriterState::noBody) {
			return ResultStatus::invalidParameter;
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


	// The connection of the request. It stays valid for the life of the connection, also after TakeOver.
	SocketAdapter& Socket() const {
		return *connection;
	}


private:
	// The text after the first '?' of target, or an empty view.
	static std::string_view QueryOf(std::string_view target) {
		std::size_t mark = target.find('?');
		if (mark == std::string_view::npos) {
			return std::string_view();
		}

		return target.substr(mark + 1U);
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


	ResultStatus WriteBytes(std::span<const uint8> bytes) {
		if (bytes.empty()) {
			return ResultStatus::ok;
		}

		return connection->WriteByteArray(bytes.data(), static_cast<uint32>(bytes.size()));
	}


	// Writes the texts in order and stops at the first error.
	ResultStatus WriteTexts(std::initializer_list<std::string_view> texts) {
		for (std::string_view text : texts) {
			std::span<const uint8> bytes(reinterpret_cast<const uint8 *>(text.data()), text.size());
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
