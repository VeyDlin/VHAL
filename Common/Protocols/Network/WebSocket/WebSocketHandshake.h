#pragma once
#include <VHAL.h>
#include <Adapter/SocketAdapter.h>
#include <Utilities/Crypto/SHA/SHA1.h>
#include <Utilities/Encoding/Base/Base64.h>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The server's side of the opening handshake (RFC 6455 4.2). The request is a plain struct of strings, so this code does not
// depend on the HTTP server's types: the HTTP server fills Request from the parsed header lines.
class WebSocketHandshake {
public:
	// The parts of an HTTP/1.1 upgrade request that the handshake checks. An absent header is an empty view.
	struct Request {
		std::string_view method;
		std::string_view httpVersion;
		std::string_view upgrade;
		std::string_view connection;
		std::string_view version;
		std::string_view key;
		// Sec-WebSocket-Protocol as the client sent it: a comma-separated list, most preferred first. May be empty.
		std::string_view protocol;
	};


private:
	// The 101 response is at most 200 bytes plus the accept key (28) and a protocol name (kMaxProtocolLength).
	static constexpr size_t kMaxResponseSize = 320;
	static constexpr size_t kMaxProtocolLength = 64;
	static constexpr std::string_view kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
	static constexpr std::string_view kBadRequest = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
	static constexpr std::string_view kUpgradeRequired =
		"HTTP/1.1 426 Upgrade Required\r\nSec-WebSocket-Version: 13\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";


public:
	// Checks the request, then answers it on socket.
	// A valid request gets "101 Switching Protocols" with Sec-WebSocket-Accept (RFC 6455 4.2.2), and the first protocol of the
	// client's list that appears in supportedProtocols as Sec-WebSocket-Protocol. selectedProtocol is set to that protocol, or
	// to the empty view when none matches. The views in supportedProtocols must outlive the connection.
	// Returns ok after the 101 was written, invalidData after a 400 (a malformed request), notSupported after a 426 (another
	// WebSocket version: RFC 6455 4.4), or the socket's error when a write fails.
	static ResultStatus Answer(
		SocketAdapter& socket,
		const Request& request,
		std::span<const std::string_view> supportedProtocols,
		std::string_view& selectedProtocol)
	{
		selectedProtocol = std::string_view();
		ResultStatus verdict = Validate(request);
		if (verdict != ResultStatus::ok) {
			return WriteRefusal(socket, verdict);
		}

		std::array<char, 28 + 1> acceptText{};
		ResultStatus status = MakeAccept(Trim(request.key), acceptText);
		if (status != ResultStatus::ok) {
			return WriteRefusal(socket, ResultStatus::invalidData);
		}

		selectedProtocol = ChooseProtocol(request.protocol, supportedProtocols);

		std::array<char, kMaxResponseSize> response{};
		size_t length = BuildSwitching(response, acceptText, selectedProtocol);
		if (length == 0) {
			return ResultStatus::unknownError;
		}

		return WriteBytes(socket, std::string_view(response.data(), length), ResultStatus::ok);
	}


	// The verdict of Answer for a request, without writing anything: ok, invalidData (400) or notSupported (426).
	static ResultStatus Validate(const Request& request) {
		if (request.method != "GET" || request.httpVersion != "HTTP/1.1") {
			return ResultStatus::invalidData;
		}

		if (!ContainsToken(request.upgrade, "websocket") || !ContainsToken(request.connection, "upgrade")) {
			return ResultStatus::invalidData;
		}

		std::string_view version = Trim(request.version);
		if (version.empty()) {
			return ResultStatus::invalidData;
		}

		if (version != "13") {
			return ResultStatus::notSupported;
		}

		std::array<char, 28 + 1> unused{};
		if (MakeAccept(Trim(request.key), unused) != ResultStatus::ok) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	// The Sec-WebSocket-Accept value of a request: the Base64 of the SHA-1 of its key and the GUID (RFC 6455 4.2.2). It writes nothing. The
	// key is trimmed of spaces and tabs first. Returns invalidData when the key is not the Base64 of 16 bytes.
	static ResultStatus AcceptValue(const Request& request, std::array<char, 28 + 1>& acceptText) {
		return MakeAccept(Trim(request.key), acceptText);
	}


	// The first item of the client's protocol list that appears in supported, compared exactly, or the empty view when none matches. The
	// protocol is a view into the list, so the views in supported must outlive the connection.
	static std::string_view ChooseProtocol(std::string_view offered, std::span<const std::string_view> supported) {
		while (!offered.empty()) {
			size_t comma = offered.find(',');
			std::string_view item = Trim(Before(offered, comma));
			if (!item.empty() && item.size() <= kMaxProtocolLength) {
				for (std::string_view candidate : supported) {
					if (candidate == item && candidate.size() <= kMaxProtocolLength) {
						return candidate;
					}
				}
			}

			if (comma == std::string_view::npos) {
				break;
			}

			offered.remove_prefix(comma + 1);
		}

		return std::string_view();
	}


private:
	static char LowerAscii(char c) {
		return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
	}


	static bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
		if (a.size() != b.size()) {
			return false;
		}

		for (size_t i = 0; i < a.size(); i++) {
			if (LowerAscii(a[i]) != LowerAscii(b[i])) {
				return false;
			}
		}

		return true;
	}


	// The text before position, or all of it when position is npos. It is built from the data pointer, not with substr, because substr
	// links the library's exception helper, which a WebSocket server image must not hold.
	static std::string_view Before(std::string_view text, size_t position) {
		size_t length = (position == std::string_view::npos) ? text.size() : position;
		return std::string_view(text.data(), length);
	}


	static std::string_view Trim(std::string_view text) {
		size_t first = 0;
		size_t last = text.size();
		while (first < last && (text[first] == ' ' || text[first] == '\t')) {
			first++;
		}

		while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t')) {
			last--;
		}

		return std::string_view(text.data() + first, last - first);
	}


	// True when one of the comma-separated items of list equals token, case-insensitively (RFC 6455 4.2.1, RFC 7230 7).
	static bool ContainsToken(std::string_view list, std::string_view token) {
		while (true) {
			size_t comma = list.find(',');
			std::string_view item = Trim(Before(list, comma));
			if (EqualsIgnoreCase(item, token)) {
				return true;
			}

			if (comma == std::string_view::npos) {
				return false;
			}

			list.remove_prefix(comma + 1);
		}
	}


	// Sec-WebSocket-Accept: the Base64 of the SHA-1 of the key followed by the GUID (RFC 6455 4.2.2). A key must be the Base64 of
	// 16 bytes, which is 24 characters.
	static ResultStatus MakeAccept(std::string_view key, std::array<char, 28 + 1>& acceptText) {
		if (key.size() != 24) {
			return ResultStatus::invalidData;
		}

		std::array<uint8, 16> nonce{};
		size_t nonceSize = 0;
		if (!Base64::DecodeToArray(key, nonce, nonceSize) || nonceSize != 16) {
			return ResultStatus::invalidData;
		}

		SHA1Hasher hasher;
		hasher.Update(key);
		hasher.Update(kGuid);
		std::array<uint8, 20> digest = hasher.Finalize();

		size_t acceptLength = Base64::Encode(std::span<char>(acceptText.data(), 28), std::span<const uint8>(digest));
		return acceptLength == 28 ? ResultStatus::ok : ResultStatus::unknownError;
	}


	// Writes the 101 response into buffer and returns its length, or 0 when the response does not fit.
	static size_t BuildSwitching(std::array<char, kMaxResponseSize>& buffer, const std::array<char, 28 + 1>& acceptText, std::string_view protocol) {
		size_t length = 0;
		bool fits = true;
		auto append = [&](std::string_view text) {
			fits = fits && length + text.size() <= buffer.size();
			if (fits) {
				for (char c : text) {
					buffer[length++] = c;
				}
			}
		};

		append("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ");
		append(std::string_view(acceptText.data(), 28));
		append("\r\n");
		if (!protocol.empty()) {
			append("Sec-WebSocket-Protocol: ");
			append(protocol);
			append("\r\n");
		}

		append("\r\n");
		return fits ? length : 0;
	}


	static ResultStatus WriteRefusal(SocketAdapter& socket, ResultStatus verdict) {
		std::string_view text = (verdict == ResultStatus::notSupported) ? kUpgradeRequired : kBadRequest;
		ResultStatus status = WriteBytes(socket, text, ResultStatus::ok);
		return (status == ResultStatus::ok) ? verdict : status;
	}


	static ResultStatus WriteBytes(SocketAdapter& socket, std::string_view text, ResultStatus successStatus) {
		ResultStatus status = socket.WriteByteArray(reinterpret_cast<const uint8*>(text.data()), static_cast<uint32>(text.size()));
		return (status == ResultStatus::ok) ? successStatus : status;
	}
};
