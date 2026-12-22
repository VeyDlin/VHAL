#pragma once
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>


enum class HttpRequestMethod : uint8 {
	Get,
	Head,
	Post,
	Put,
	Delete,
	Options
};


enum class HttpVersion : uint8 {
	Http10,
	Http11
};


// The request line and the header fields of one request, as the parser read them.
struct HttpRequestHead {
	HttpRequestMethod method = HttpRequestMethod::Get;
	HttpVersion version = HttpVersion::Http11;
	// Origin-form target: starts with '/' and includes the query. Valid until the parser reads the next request line.
	std::string_view target;
	bool hasContentLength = false;
	uint64 contentLength = 0;
	// HTTP/1.1 unless Connection: close. HTTP/1.0 only with Connection: keep-alive.
	bool keepAlive = false;
	// HTTP/1.1 with an Expect header whose value is 100-continue, compared without case. HTTP/1.0 ignores the expectation.
	bool expectsContinue = false;
};


// The text from start, at most count characters. A start past the end gives an empty view, and a count past the end is cut to the
// characters that remain. The view is built from the pointer, so no call can throw.
constexpr std::string_view HttpSlice(std::string_view text, std::size_t start, std::size_t count) {
	std::size_t from = start > text.size() ? text.size() : start;
	std::size_t remaining = text.size() - from;
	std::size_t length = count > remaining ? remaining : count;
	return std::string_view(text.data() + from, length);
}


// Parses one HTTP/1.0 or HTTP/1.1 request head and its Content-Length body from bytes that arrive in any pieces. Feed() returns
// the first event that the bytes produced. A line ends at LF, and one CR before the LF is not part of the line. A line may hold
// LineBytes bytes: a longer request line is refused with 414, a longer header line with 431. Captured header values are copied
// into CaptureBytes of storage. Each captured value also spends CaptureRecordBytes of bookkeeping from that storage.
template <std::size_t LineBytes, std::size_t CaptureBytes>
class HttpRequestParser {
public:
	enum class Event : uint8 {
		needMore,
		headComplete,
		bodyPiece,
		requestComplete,
		failed
	};


	// Storage that each captured value spends besides its own bytes. It is counted against CaptureBytes.
	static constexpr std::size_t CaptureRecordBytes = 2U * sizeof(uint32);


private:
	enum class Phase : uint8 {
		requestLine,
		headerLine,
		headReady,
		body,
		complete,
		failed
	};


	struct CaptureRecord {
		uint32 index;
		uint32 length;
	};


	static constexpr uint16 StatusBadRequest = 400;
	static constexpr uint16 StatusUriTooLong = 414;
	static constexpr uint16 StatusHeaderTooLarge = 431;
	static constexpr uint16 StatusNotImplemented = 501;
	static constexpr uint16 StatusVersionNotSupported = 505;

	std::span<const std::string_view> capturedNames;
	Phase phase = Phase::requestLine;
	uint16 failureStatus = 0;
	HttpRequestHead head;
	bool hostSeen = false;
	bool connectionClose = false;
	bool connectionKeepAlive = false;
	uint64 bodyRemaining = 0;
	std::span<const uint8> bodyPieceView;
	std::size_t lineSize = 0;
	// One byte above LineBytes holds the CR of a line that is exactly LineBytes long.
	char lineBuffer[LineBytes + 1] = {};
	char targetBuffer[LineBytes + 1] = {};
	std::size_t captureUsed = 0;
	uint8 captureBuffer[CaptureBytes] = {};


public:
	explicit HttpRequestParser(std::span<const std::string_view> names)
		: capturedNames(names) {
	}


	// Takes bytes from input and returns the first event they produced. consumed receives the number of bytes taken from input;
	// the rest of input belongs to the next event. needMore means the input ran out before an event.
	Event Feed(std::span<const uint8> input, std::size_t& consumed) {
		consumed = 0;
		if (phase == Phase::failed) {
			return Event::failed;
		}

		if (phase == Phase::complete) {
			phase = Phase::requestLine;
			return Event::requestComplete;
		}

		if (phase == Phase::headReady) {
			if (bodyRemaining == 0) {
				phase = Phase::requestLine;
				return Event::requestComplete;
			}

			phase = Phase::body;
		}

		if (phase == Phase::body) {
			return FeedBody(input, consumed);
		}

		return FeedLines(input, consumed);
	}


	// The request line and the header fields. Valid after headComplete.
	const HttpRequestHead& Head() const {
		return head;
	}


	// The bytes of the last bodyPiece event. Valid until the next Feed.
	std::span<const uint8> BodyPiece() const {
		return bodyPieceView;
	}


	// The status of the refusal after a failed event: 400, 414, 431, 501 or 505.
	uint16 FailureStatus() const {
		return failureStatus;
	}


	// The value of the name at index in the names given to the constructor, from the first header with that name, compared
	// ASCII case-insensitively. Returns false when the request has no such header. The view is valid until the parser reads the
	// next request line or Reset().
	bool Captured(std::size_t index, std::string_view& value) const {
		std::size_t position = FindCaptureRecord(index);
		if (position == captureUsed) {
			return false;
		}

		CaptureRecord record = {};
		std::memcpy(&record, captureBuffer + position, sizeof(record));
		const char *bytes = reinterpret_cast<const char *>(captureBuffer + position + sizeof(record));
		value = std::string_view(bytes, record.length);
		return true;
	}


	// Drops all state, including a partly read line and a failure. Used after a timeout.
	void Reset() {
		phase = Phase::requestLine;
		failureStatus = 0;
		lineSize = 0;
		StartRequest();
	}


private:
	Event FeedBody(std::span<const uint8> input, std::size_t& consumed) {
		if (input.empty()) {
			return Event::needMore;
		}

		std::size_t count = input.size();
		if (bodyRemaining < count) {
			count = static_cast<std::size_t>(bodyRemaining);
		}

		bodyPieceView = input.first(count);
		consumed = count;
		bodyRemaining -= static_cast<uint64>(count);
		if (bodyRemaining == 0) {
			phase = Phase::complete;
		}

		return Event::bodyPiece;
	}


	Event FeedLines(std::span<const uint8> input, std::size_t& consumed) {
		while (consumed < input.size()) {
			uint8 byte = input[consumed];
			consumed++;
			Event event = AddByte(byte);
			if (event != Event::needMore) {
				return event;
			}
		}

		return Event::needMore;
	}


	Event AddByte(uint8 byte) {
		if (byte != '\n') {
			if (lineSize == LineBytes + 1) {
				return Fail(LineOverflowStatus());
			}

			lineBuffer[lineSize] = static_cast<char>(byte);
			lineSize++;
			return Event::needMore;
		}

		std::size_t contentSize = lineSize;
		if (contentSize > 0 && lineBuffer[contentSize - 1] == '\r') {
			contentSize--;
		}

		lineSize = 0;
		if (contentSize > LineBytes) {
			return Fail(LineOverflowStatus());
		}

		return ProcessLine(contentSize);
	}


	Event ProcessLine(std::size_t size) {
		if (phase == Phase::requestLine) {
			if (size == 0) {
				return Event::needMore;
			}

			return ParseRequestLine(size);
		}

		if (size == 0) {
			return FinishHead();
		}

		return ParseHeaderLine(size);
	}


	uint16 LineOverflowStatus() const {
		if (phase == Phase::requestLine) {
			return StatusUriTooLong;
		}

		return StatusHeaderTooLarge;
	}


	Event ParseRequestLine(std::size_t size) {
		std::string_view line(lineBuffer, size);
		std::size_t firstSpace = line.find(' ');
		if (firstSpace == std::string_view::npos) {
			return Fail(StatusBadRequest);
		}

		std::size_t secondSpace = line.find(' ', firstSpace + 1);
		if (secondSpace == std::string_view::npos) {
			return Fail(StatusBadRequest);
		}

		std::string_view methodText = HttpSlice(line, 0U, firstSpace);
		std::string_view target = HttpSlice(line, firstSpace + 1U, secondSpace - firstSpace - 1U);
		std::string_view versionText = HttpSlice(line, secondSpace + 1U, line.size());

		if (!IsToken(methodText)) {
			return Fail(StatusBadRequest);
		}

		HttpRequestMethod method = HttpRequestMethod::Get;
		if (!MatchMethod(methodText, method)) {
			return Fail(StatusNotImplemented);
		}

		if (target.empty() || target.front() != '/' || !AllVisible(target)) {
			return Fail(StatusBadRequest);
		}

		if (!IsVersionText(versionText)) {
			return Fail(StatusBadRequest);
		}

		HttpVersion version = HttpVersion::Http11;
		if (versionText == "HTTP/1.0") {
			version = HttpVersion::Http10;
		} else if (versionText != "HTTP/1.1") {
			return Fail(StatusVersionNotSupported);
		}

		StartRequest();
		head.method = method;
		head.version = version;
		std::memcpy(targetBuffer, target.data(), target.size());
		head.target = std::string_view(targetBuffer, target.size());
		phase = Phase::headerLine;
		return Event::needMore;
	}


	Event ParseHeaderLine(std::size_t size) {
		std::string_view line(lineBuffer, size);
		if (line.front() == ' ' || line.front() == '\t') {
			return Fail(StatusBadRequest);
		}

		std::size_t colon = line.find(':');
		if (colon == std::string_view::npos) {
			return Fail(StatusBadRequest);
		}

		std::string_view name = HttpSlice(line, 0U, colon);
		if (!IsToken(name)) {
			return Fail(StatusBadRequest);
		}

		std::string_view value = Trim(HttpSlice(line, colon + 1U, line.size()));
		if (!IsFieldValue(value)) {
			return Fail(StatusBadRequest);
		}

		if (EqualsIgnoreCase(name, "Content-Length")) {
			uint64 length = 0;
			if (!ParseDecimal(value, length)) {
				return Fail(StatusBadRequest);
			}

			if (head.hasContentLength && length != head.contentLength) {
				return Fail(StatusBadRequest);
			}

			head.hasContentLength = true;
			head.contentLength = length;
		} else if (EqualsIgnoreCase(name, "Transfer-Encoding")) {
			return Fail(StatusNotImplemented);
		} else if (EqualsIgnoreCase(name, "Connection")) {
			ReadConnectionTokens(value);
		} else if (EqualsIgnoreCase(name, "Host")) {
			hostSeen = true;
		} else if (EqualsIgnoreCase(name, "Expect") && head.version == HttpVersion::Http11 && EqualsIgnoreCase(value, "100-continue")) {
			head.expectsContinue = true;
		}

		return CaptureHeader(name, value);
	}


	Event FinishHead() {
		if (head.version == HttpVersion::Http11) {
			if (!hostSeen) {
				return Fail(StatusBadRequest);
			}

			head.keepAlive = !connectionClose;
		} else {
			head.keepAlive = connectionKeepAlive && !connectionClose;
		}

		bodyRemaining = head.contentLength;
		phase = Phase::headReady;
		return Event::headComplete;
	}


	// Stores the value of each captured name that the header names, unless that name already has a value in this request.
	Event CaptureHeader(std::string_view name, std::string_view value) {
		for (std::size_t index = 0; index < capturedNames.size(); index++) {
			if (!EqualsIgnoreCase(name, capturedNames[index]) || FindCaptureRecord(index) != captureUsed) {
				continue;
			}

			std::size_t cost = CaptureRecordBytes + value.size();
			if (cost > CaptureBytes - captureUsed) {
				return Fail(StatusHeaderTooLarge);
			}

			CaptureRecord record = {};
			record.index = static_cast<uint32>(index);
			record.length = static_cast<uint32>(value.size());
			std::memcpy(captureBuffer + captureUsed, &record, sizeof(record));
			if (!value.empty()) {
				std::memcpy(captureBuffer + captureUsed + sizeof(record), value.data(), value.size());
			}

			captureUsed += cost;
		}

		return Event::needMore;
	}


	void ReadConnectionTokens(std::string_view value) {
		std::string_view rest = value;
		while (true) {
			std::size_t comma = rest.find(',');
			std::string_view token = Trim(HttpSlice(rest, 0U, comma));
			if (EqualsIgnoreCase(token, "close")) {
				connectionClose = true;
			} else if (EqualsIgnoreCase(token, "keep-alive")) {
				connectionKeepAlive = true;
			}

			if (comma == std::string_view::npos) {
				return;
			}

			rest.remove_prefix(comma + 1);
		}
	}


	// Position of the record of the captured name at index, or captureUsed when that name has no record yet.
	std::size_t FindCaptureRecord(std::size_t index) const {
		std::size_t position = 0;
		while (position < captureUsed) {
			CaptureRecord record = {};
			std::memcpy(&record, captureBuffer + position, sizeof(record));
			if (record.index == index) {
				return position;
			}

			position += sizeof(record) + record.length;
		}

		return captureUsed;
	}


	void StartRequest() {
		head = HttpRequestHead();
		hostSeen = false;
		connectionClose = false;
		connectionKeepAlive = false;
		bodyRemaining = 0;
		bodyPieceView = std::span<const uint8>();
		captureUsed = 0;
	}


	Event Fail(uint16 status) {
		phase = Phase::failed;
		failureStatus = status;
		return Event::failed;
	}


	static bool MatchMethod(std::string_view text, HttpRequestMethod& method) {
		if (text == "GET") {
			method = HttpRequestMethod::Get;
		} else if (text == "HEAD") {
			method = HttpRequestMethod::Head;
		} else if (text == "POST") {
			method = HttpRequestMethod::Post;
		} else if (text == "PUT") {
			method = HttpRequestMethod::Put;
		} else if (text == "DELETE") {
			method = HttpRequestMethod::Delete;
		} else if (text == "OPTIONS") {
			method = HttpRequestMethod::Options;
		} else {
			return false;
		}

		return true;
	}


	// HTTP/d.d with one digit on each side of the dot. The version itself is checked by the caller.
	static bool IsVersionText(std::string_view text) {
		return text.size() == 8 && text.starts_with("HTTP/") && IsDigit(text[5]) && text[6] == '.' && IsDigit(text[7]);
	}


	static bool IsDigit(char character) {
		return character >= '0' && character <= '9';
	}


	static bool IsTokenCharacter(char character) {
		if (IsDigit(character)) {
			return true;
		}

		char lower = ToLower(character);
		if (lower >= 'a' && lower <= 'z') {
			return true;
		}

		constexpr std::string_view Punctuation = "!#$%&'*+-.^_`|~";
		return Punctuation.find(character) != std::string_view::npos;
	}


	// A name or method is a non-empty RFC 9110 token.
	static bool IsToken(std::string_view text) {
		if (text.empty()) {
			return false;
		}

		for (char character : text) {
			if (!IsTokenCharacter(character)) {
				return false;
			}
		}

		return true;
	}


	// Visible ASCII only: 0x21 to 0x7E.
	static bool AllVisible(std::string_view text) {
		for (char character : text) {
			unsigned char code = static_cast<unsigned char>(character);
			if (code < 0x21 || code > 0x7E) {
				return false;
			}
		}

		return true;
	}


	// A field value holds no control characters except HTAB.
	static bool IsFieldValue(std::string_view text) {
		for (char character : text) {
			unsigned char code = static_cast<unsigned char>(character);
			if (code == '\t') {
				continue;
			}

			if (code < 0x20 || code == 0x7F) {
				return false;
			}
		}

		return true;
	}


	static std::string_view Trim(std::string_view text) {
		while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
			text.remove_prefix(1);
		}

		while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
			text.remove_suffix(1);
		}

		return text;
	}


	// Reads an unsigned decimal. Fails on any other character, on an empty text, or on a value above the uint64 range.
	static bool ParseDecimal(std::string_view text, uint64& value) {
		if (text.empty()) {
			return false;
		}

		uint64 result = 0;
		for (char character : text) {
			if (!IsDigit(character)) {
				return false;
			}

			uint64 digit = static_cast<uint64>(character - '0');
			if (result > (std::numeric_limits<uint64>::max() - digit) / 10U) {
				return false;
			}

			result = result * 10U + digit;
		}

		value = result;
		return true;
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

		for (std::size_t index = 0; index < left.size(); index++) {
			if (ToLower(left[index]) != ToLower(right[index])) {
				return false;
			}
		}

		return true;
	}
};
