#pragma once
#include <VHAL.h>
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/WebSocket/WebSocketConnection.h>
#include <System/System.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// The identity of one session of a WebSocketServer: the slot that holds it, and the generation that the slot got when the session was
// adopted. A slot that is reused gets a new generation, so the id of a session that has ended is refused, even when its slot now holds
// another session. Generation 0 belongs to no session, so a default id refers to nothing.
struct WebSocketSessionId {
	uint8 slot = 0U;
	uint32 generation = 0U;
};


// A fixed pool of WebSocket sessions over accepted sockets. Each session is a WebSocketConnection built in one of MaxSessions slots, so the
// pool uses no heap. The application adopts the socket of an upgrade with Adopt(), which WebSocketUpgrade calls, and then addresses the
// session by its WebSocketSessionId. Process() steps every open session once and frees the slot of each session that has ended. Each
// callback receives the id of its session. Not thread-safe: one task calls Process(), Adopt() and the send calls.
//
// A session ends when its connection ends: the peer closes, a protocol failure is found, a write fails, or the close handshake times out.
// The connection closes its socket then, which frees the listener's pool slot of that socket.
template <uint8 MaxSessions, std::size_t MaxMessageSize>
class WebSocketServer {
	static_assert(MaxSessions > 0U, "WebSocketServer needs at least one session slot");
	static_assert(MaxMessageSize > 0U, "WebSocketServer needs a message limit above zero");


private:
	using Connection = WebSocketConnection<MaxMessageSize>;


	// The close timeout and the write timeout before SetTimeouts() is called, in milliseconds.
	static constexpr uint32 DefaultCloseTimeoutMs = 5000U;
	static constexpr uint32 DefaultWriteTimeoutMs = 1000U;


	struct Session {
		WebSocketSessionId id;
		std::optional<Connection> connection;
	};


public:
	// Runs when a session is adopted, after its 101 was written. protocol is the subprotocol chosen for the session, or an empty view.
	Callback::Function<void(WebSocketSessionId id, std::string_view protocol)> onOpen;
	// One piece of a message of a session, in order; see WebSocketConnection::onMessage. The piece is valid only while the callback runs.
	Callback::Function<void(WebSocketSessionId id, std::span<const uint8> piece, bool text, bool first, bool last)> onMessage;
	// Runs once when a session ends, with the close code of its connection (see WebSocketConnection::onClose).
	Callback::Function<void(WebSocketSessionId id, uint16 code)> onClose;


private:
	std::array<Session, MaxSessions> sessions{};
	std::span<const std::string_view> protocols;
	uint32 closeTimeoutMs = DefaultCloseTimeoutMs;
	uint32 writeTimeoutMs = DefaultWriteTimeoutMs;


public:
	WebSocketServer() {
		for (std::size_t index = 0U; index < MaxSessions; index++) {
			sessions[index].id.slot = static_cast<uint8>(index);
		}
	}


	WebSocketServer(const WebSocketServer&) = delete;
	WebSocketServer& operator=(const WebSocketServer&) = delete;


	// The subprotocols that the server accepts, most preferred first. The views must outlive the server. Empty by default, so no protocol
	// is chosen.
	void SetSupportedProtocols(std::span<const std::string_view> supported) {
		protocols = supported;
	}


	std::span<const std::string_view> SupportedProtocols() const {
		return protocols;
	}


	// closeMs: how long a close that this side started waits for the peer's close frame. writeMs: how long each write of a session waits
	// for the socket to take its bytes. Both apply to the sessions adopted afterwards.
	void SetTimeouts(uint32 closeMs, uint32 writeMs) {
		closeTimeoutMs = closeMs;
		writeTimeoutMs = writeMs;
	}


	// True when Adopt() would find a slot. A slot whose session has ended counts as free.
	bool HasFreeSession() const {
		for (const Session& session : sessions) {
			if (IsFree(session)) {
				return true;
			}
		}

		return false;
	}


	// Puts socket into a free slot as a new session, and runs onOpen with protocol. The socket must be taken over and open. busy: no slot
	// is free, and nothing was done; the caller then closes the socket.
	Result<WebSocketSessionId> Adopt(SocketAdapter& socket, std::string_view protocol) {
		Session *session = FindFreeSession();
		if (session == nullptr) {
			return ResultStatus::busy;
		}

		session->id.generation++;
		if (session->id.generation == 0U) {
			session->id.generation = 1U;
		}

		uint8 slot = session->id.slot;
		session->connection.emplace(socket, Callback::Function<uint32()>(&ReadClock), closeTimeoutMs, writeTimeoutMs);
		Connection& connection = *session->connection;
		connection.onMessage = [this, slot](std::span<const uint8> piece, bool text, bool first, bool last) {
			DeliverMessage(slot, piece, text, first, last);
		};
		connection.onClose = [this, slot](uint16 code) {
			DeliverClose(slot, code);
		};

		if (onOpen) {
			onOpen(session->id, protocol);
		}

		return session->id;
	}


	// Steps every open session once, and frees the slot of each session that has ended. Reads never wait. Returns true when a session took bytes
	// or ended. More may be left then, since a step reads once, so a loop that sleeps between its calls sleeps only after a call that returned
	// false.
	bool Process() {
		bool progress = false;
		for (Session& session : sessions) {
			if (!session.connection) {
				continue;
			}

			if (session.connection->Process() == ResultStatus::ok) {
				progress = true;
			}

			if (session.connection->GetCloseCode() != 0U) {
				session.connection.reset();
				progress = true;
			}
		}

		return progress;
	}


	// Sends a text message to the session. invalidParameter: the id is not that of a live session, or the text is not UTF-8.
	ResultStatus SendText(WebSocketSessionId id, std::string_view text) {
		Session *session = FindSession(id);
		if (session == nullptr) {
			return ResultStatus::invalidParameter;
		}

		return session->connection->SendText(text);
	}


	ResultStatus SendBinary(WebSocketSessionId id, std::span<const uint8> data) {
		Session *session = FindSession(id);
		if (session == nullptr) {
			return ResultStatus::invalidParameter;
		}

		return session->connection->SendBinary(data);
	}


	// Starts the close handshake of the session with code. invalidParameter: the id is not that of a live session.
	ResultStatus Close(WebSocketSessionId id, uint16 code = 1000U) {
		Session *session = FindSession(id);
		if (session == nullptr) {
			return ResultStatus::invalidParameter;
		}

		return session->connection->Close(code);
	}


	// True when the id is that of a live session whose connection is open.
	bool IsOpen(WebSocketSessionId id) const {
		if (id.slot >= MaxSessions) {
			return false;
		}

		const Session& session = sessions[id.slot];
		return session.connection && session.id.generation == id.generation && session.connection->IsOpen();
	}


	// Sends the text to every open session. Every open session is tried, even after a failure. The result is the first failure, or ok.
	ResultStatus Broadcast(std::string_view text) {
		ResultStatus result = ResultStatus::ok;
		for (Session& session : sessions) {
			if (session.connection && session.connection->IsOpen()) {
				ResultStatus status = session.connection->SendText(text);
				if (status != ResultStatus::ok && result == ResultStatus::ok) {
					result = status;
				}
			}
		}

		return result;
	}


	// Sends the binary data to every open session, with the same result rule as Broadcast().
	ResultStatus BroadcastBinary(std::span<const uint8> data) {
		ResultStatus result = ResultStatus::ok;
		for (Session& session : sessions) {
			if (session.connection && session.connection->IsOpen()) {
				ResultStatus status = session.connection->SendBinary(data);
				if (status != ResultStatus::ok && result == ResultStatus::ok) {
					result = status;
				}
			}
		}

		return result;
	}


private:
	static uint32 ReadClock() {
		return System::GetTick32();
	}


	// A slot is free when it holds no connection, or when its connection has ended.
	static bool IsFree(const Session& session) {
		return !session.connection || session.connection->GetCloseCode() != 0U;
	}


	Session *FindFreeSession() {
		for (Session& session : sessions) {
			if (IsFree(session)) {
				return &session;
			}
		}

		return nullptr;
	}


	// The session with the id, or null when the id is not that of a live session. A session that has ended and not yet been freed still
	// has its connection, so its sends return the connection's noConnection.
	Session *FindSession(WebSocketSessionId id) {
		if (id.slot >= MaxSessions) {
			return nullptr;
		}

		Session& session = sessions[id.slot];
		if (!session.connection || session.id.generation != id.generation) {
			return nullptr;
		}

		return &session;
	}


	void DeliverMessage(uint8 slot, std::span<const uint8> piece, bool text, bool first, bool last) {
		if (onMessage) {
			onMessage(sessions[slot].id, piece, text, first, last);
		}
	}


	void DeliverClose(uint8 slot, uint16 code) {
		if (onClose) {
			onClose(sessions[slot].id, code);
		}
	}
};
