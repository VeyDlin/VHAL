#pragma once
// The sockets of the UDP module of the interface (stage 1b-2): a fixed table of sockets, each with its port, its broadcast flag and its receive
// queue, and a fixed table of the multicast memberships of all of them. A socket is found by its handle, the slot and the generation, so the
// handle of a closed socket is refused. The table holds state and finds things; the protocol rules are in Interface.h, which reads and writes
// the table through these methods.
//
// The ephemeral ports are those of RFC 6335 section 6, 49152 to 65535. A port of 0 at OpenUdp picks the first one after the last one chosen
// that no open socket holds, so the ports cycle through the range.
//
// A multicast membership maps a group to the MAC address of RFC 1112 section 6.4: 01:00:5E, then the low 23 bits of the group address.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Buffer/VariableRecordQueue.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <type_traits>


namespace TcpIp {


// The DHCP client's mark of a socket (Interface::MarkUnaddressed): the socket may send from 0.0.0.0 and receive with no address. It exists only
// in an interface built with Dhcp(); the other kind is empty, and takes no bytes.
struct DhcpSocketMark {
	bool unaddressed = false;
};


struct NoDhcpSocketMark {
};


// The DHCP server's mark of a socket (Interface::MarkDhcpServer): the socket takes a datagram from 0.0.0.0 to the limited broadcast on its port.
// It exists only in an interface built with DhcpServer(). The other kind is empty and has its own type, so the two empty members of a socket
// never share a type, and an interface without either mark keeps the size of its socket.
struct DhcpServerSocketMark {
	bool server = false;
};


struct NoDhcpServerSocketMark {
};


// The table of an interface built with Udp(sockets, receiveBytes) and MulticastGroups(groups). Sockets is at most 255, since a handle keeps the
// index in a byte. Groups is zero when the interface has no multicast, and the table then holds no memberships. DhcpEnabled is Dhcp(), and
// DhcpServerEnabled is DhcpServer().
template <std::size_t Sockets, std::size_t ReceiveBytes, std::size_t Groups, bool DhcpEnabled = false, bool DhcpServerEnabled = false>
class UdpSocketTable {
public:
	struct Socket {
		bool open = false;
		bool allowBroadcast = false;
		uint16 generation = 0U;
		uint16 localPort = 0U;
		[[no_unique_address]] std::conditional_t<DhcpEnabled, DhcpSocketMark, NoDhcpSocketMark> dhcp{};
		[[no_unique_address]] std::conditional_t<DhcpServerEnabled, DhcpServerSocketMark, NoDhcpServerSocketMark> dhcpServer{};
		VariableRecordQueue<Endpoint, ReceiveBytes> queue{};
	};


	struct Membership {
		bool used = false;
		uint8 socketIndex = 0U;
		Ipv4Address group{};
	};


	static constexpr std::size_t noSocket = Sockets;
	static constexpr uint16 ephemeralFirst = 49152U;
	static constexpr uint16 ephemeralLast = 65535U;
	static constexpr uint32 ephemeralCount = 16384U;

	std::array<Socket, Sockets> sockets{};
	std::array<Membership, Groups> memberships{};
	uint16 ephemeralHint = ephemeralFirst;
	// The time of the last Port Unreachable sent, for the rate limit of the errors (RFC 1122 section 3.2.2). Only valid after the first one.
	bool hasLastPortUnreachable = false;
	uint32 lastPortUnreachableMs = 0U;


	// The open socket of handle, or nullptr when the handle is stale, invalid, or names no socket of this table.
	Socket* Resolve(UdpSocket handle) {
		if (handle.index >= Sockets) {
			return nullptr;
		}

		Socket& slot = sockets[handle.index];
		if (!slot.open || slot.generation != handle.generation) {
			return nullptr;
		}

		return &slot;
	}


	const Socket* Resolve(UdpSocket handle) const {
		if (handle.index >= Sockets) {
			return nullptr;
		}

		const Socket& slot = sockets[handle.index];
		if (!slot.open || slot.generation != handle.generation) {
			return nullptr;
		}

		return &slot;
	}


	// True when an open socket holds port.
	bool PortInUse(uint16 port) const {
		for (const Socket& slot : sockets) {
			if (slot.open && slot.localPort == port) {
				return true;
			}
		}

		return false;
	}


	// The first ephemeral port, from the port after the last one chosen, that no open socket holds. found is false when every port is in use.
	uint16 ChooseEphemeralPort(bool& found) {
		found = false;
		uint16 result = 0U;
		uint32 hintOffset = static_cast<uint32>(ephemeralHint - ephemeralFirst);
		for (uint32 step = 0U; step < ephemeralCount; step++) {
			uint32 offset = (hintOffset + step) % ephemeralCount;
			uint16 port = static_cast<uint16>(ephemeralFirst + offset);
			if (!PortInUse(port)) {
				found = true;
				result = port;
				ephemeralHint = port == ephemeralLast ? ephemeralFirst : static_cast<uint16>(port + 1U);
				break;
			}
		}

		return result;
	}


	// Opens a socket on port in the first free slot, with a new generation. The handle is invalid when every slot is open.
	UdpSocket Open(uint16 port, bool allowBroadcast) {
		for (std::size_t index = 0U; index < Sockets; index++) {
			Socket& slot = sockets[index];
			if (!slot.open) {
				slot.open = true;
				slot.allowBroadcast = allowBroadcast;
				if constexpr (DhcpEnabled) {
					slot.dhcp.unaddressed = false;
				}

				if constexpr (DhcpServerEnabled) {
					slot.dhcpServer.server = false;
				}
				slot.localPort = port;
				slot.generation = NextGeneration(slot.generation);
				slot.queue.Clear();
				UdpSocket handle;
				handle.index = static_cast<uint8>(index);
				handle.generation = slot.generation;
				return handle;
			}
		}

		return UdpSocket{};
	}


	// Closes the socket of handle, empties its queue and drops its memberships. Returns false for a stale handle, which changes nothing.
	bool Close(UdpSocket handle) {
		Socket* slot = Resolve(handle);
		if (slot == nullptr) {
			return false;
		}

		slot->open = false;
		slot->queue.Clear();
		for (Membership& membership : memberships) {
			if (membership.used && membership.socketIndex == handle.index) {
				membership.used = false;
			}
		}

		return true;
	}


	// The receiving socket of a datagram to port: the first open socket on that port. For a multicast group, the socket must have joined the group.
	// noSocket when there is none.
	std::size_t FindReceiver(uint16 port, bool multicast, Ipv4Address group) const {
		for (std::size_t index = 0U; index < Sockets; index++) {
			const Socket& slot = sockets[index];
			if (!slot.open || slot.localPort != port) {
				continue;
			}

			if (!multicast || SocketJoined(index, group)) {
				return index;
			}
		}

		return noSocket;
	}


	// True when the socket at index has joined group.
	bool SocketJoined(std::size_t index, Ipv4Address group) const {
		for (const Membership& membership : memberships) {
			if (membership.used && membership.socketIndex == index && membership.group == group) {
				return true;
			}
		}

		return false;
	}


	// True when some socket has joined group.
	bool GroupJoined(Ipv4Address group) const {
		for (const Membership& membership : memberships) {
			if (membership.used && membership.group == group) {
				return true;
			}
		}

		return false;
	}


	// Joins group for the socket at index. A socket that has it already is ok. busy when the table holds no more memberships.
	ResultStatus Join(std::size_t index, Ipv4Address group) {
		if (SocketJoined(index, group)) {
			return ResultStatus::ok;
		}

		for (Membership& membership : memberships) {
			if (!membership.used) {
				membership.used = true;
				membership.socketIndex = static_cast<uint8>(index);
				membership.group = group;
				return ResultStatus::ok;
			}
		}

		return ResultStatus::busy;
	}


	// Leaves group for the socket at index. notFound when it had not joined.
	ResultStatus Leave(std::size_t index, Ipv4Address group) {
		for (Membership& membership : memberships) {
			if (membership.used && membership.socketIndex == index && membership.group == group) {
				membership.used = false;
				return ResultStatus::ok;
			}
		}

		return ResultStatus::notFound;
	}


	// The MAC address of a multicast group (RFC 1112 section 6.4): 01:00:5E, then the low 23 bits of the group address.
	static MacAddress MulticastMacOf(Ipv4Address group) {
		MacAddress result;
		result.bytes[0] = 0x01U;
		result.bytes[1] = 0x00U;
		result.bytes[2] = 0x5EU;
		result.bytes[3] = static_cast<uint8>(group.bytes[1] & 0x7FU);
		result.bytes[4] = group.bytes[2];
		result.bytes[5] = group.bytes[3];
		return result;
	}


	static uint16 NextGeneration(uint16 generation) {
		uint16 next = static_cast<uint16>(generation + 1U);
		if (next == 0U) {
			next = 1U;
		}

		return next;
	}
};


// The table of an interface without Udp(): no storage, since the member is [[no_unique_address]].
struct NoUdpSocketTable {
};


}
