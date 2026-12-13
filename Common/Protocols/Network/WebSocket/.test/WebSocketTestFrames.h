#pragma once
#include "ScriptedSocket.h"
#include <Utilities/Crypto/Sha/Sha1.h>
#include <Utilities/Encoding/Base/Base64.h>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// The WebSocket test helpers: the frames of RFC 6455 section 5 as the tests write them, and a ScriptedSocket that answers the
// opening handshake with the RFC 6455 accept key. The generic socket fake is in ScriptedSocket.h, and the MQTT tests use it alone.


// A ScriptedSocket that answers a WebSocket upgrade request. When answerHandshake is set, the first request written (ending in CRLF
// CRLF) is answered by pushing handshakeHead + handshakeTail to the front of the script. "{ACCEPT}" in handshakeHead is replaced by
// the accept key computed from the request's Sec-WebSocket-Key (RFC 6455 4.2.2).
class WebSocketScriptedSocket : public ScriptedSocket {
public:
	bool answerHandshake = false;
	std::string handshakeHead;
	std::vector<uint8> handshakeTail;
	size_t requestEnd = 0;


	ResultStatus WriteByteArray(const uint8* buffer, uint32 size) override {
		ResultStatus status = ScriptedSocket::WriteByteArray(buffer, size);
		if (status == ResultStatus::ok && answerHandshake && requestEnd == 0) {
			std::string text(written.begin(), written.end());
			size_t end = text.find("\r\n\r\n");
			if (end != std::string::npos) {
				requestEnd = end + 4;
				AnswerHandshake(text);
			}
		}

		return status;
	}


private:
	void AnswerHandshake(const std::string& request) {
		std::string keyLine = "Sec-WebSocket-Key: ";
		size_t keyStart = request.find(keyLine);
		std::string key = request.substr(keyStart + keyLine.size(), 24);

		Sha1Hasher hasher;
		hasher.Update(std::string_view(key));
		hasher.Update(std::string_view("258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
		std::array<uint8, 20> digest = hasher.Finalize();
		char accept[32] = {};
		size_t length = Base64::Encode(std::span<char>(accept, sizeof(accept)), std::span<const uint8>(digest));

		std::string head = handshakeHead;
		size_t placeholder = head.find("{ACCEPT}");
		if (placeholder != std::string::npos) {
			head.replace(placeholder, 8, std::string(accept, length));
		}

		std::vector<uint8> bytes(head.begin(), head.end());
		bytes.insert(bytes.end(), handshakeTail.begin(), handshakeTail.end());

		Step step;
		step.bytes = bytes;
		script.push_front(step);
	}
};


// Deterministic random source: call n returns 0x9E3779B9 * (n + 1). Calls 0..3 make the handshake key, and frame k
// uses call 4 + k for its mask. MaskFor(k) gives that mask.
struct TestRandom {
	uint32 calls = 0;


	uint32 Next() {
		uint32 value = 0x9E3779B9u * (calls + 1);
		calls++;
		return value;
	}


	static uint32 MaskFor(uint32 frameIndex) {
		return 0x9E3779B9u * (frameIndex + 5);
	}
};


// The length and mask bytes use their own shifts, not ByteConverter: the test checks the wire layout the client parses and sends.
inline void AppendLength(std::vector<uint8>& out, uint64 length, bool masked) {
	uint8 maskBit = masked ? 0x80 : 0x00;
	if (length < 126) {
		out.push_back(static_cast<uint8>(maskBit | length));
	} else if (length <= 0xFFFF) {
		out.push_back(static_cast<uint8>(maskBit | 126));
		out.push_back(static_cast<uint8>(length >> 8));
		out.push_back(static_cast<uint8>(length));
	} else {
		out.push_back(static_cast<uint8>(maskBit | 127));
		for (int shift = 56; shift >= 0; shift -= 8) {
			out.push_back(static_cast<uint8>(length >> shift));
		}
	}
}


// Unmasked frame as a server sends it, with minimal length encoding.
inline std::vector<uint8> ServerFrame(bool fin, uint8 opcode, const std::vector<uint8>& payload) {
	std::vector<uint8> out;
	out.push_back(static_cast<uint8>((fin ? 0x80 : 0x00) | opcode));
	AppendLength(out, payload.size(), false);
	out.insert(out.end(), payload.begin(), payload.end());
	return out;
}


// Masked frame as a client must send it.
inline std::vector<uint8> ClientFrame(bool fin, uint8 opcode, uint32 mask, const std::vector<uint8>& payload) {
	std::vector<uint8> out;
	out.push_back(static_cast<uint8>((fin ? 0x80 : 0x00) | opcode));
	AppendLength(out, payload.size(), true);
	// The mask key is split with the shifts here, not ByteConverter, for the same reason as AppendLength.
	std::vector<uint8> key = { static_cast<uint8>(mask >> 24), static_cast<uint8>(mask >> 16),
		static_cast<uint8>(mask >> 8), static_cast<uint8>(mask) };
	out.insert(out.end(), key.begin(), key.end());
	for (size_t i = 0; i < payload.size(); i++) {
		out.push_back(payload[i] ^ key[i & 3]);
	}

	return out;
}
