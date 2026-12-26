#pragma once
#include <Adapter/BleAdapter.h>
#include <cstdint>


// Counts the buffers that the adapter holds in the pool of the host's ATT layer. The notifications and indications of the server and the writes
// without response of the client share that pool (att.c, att_pool, CONFIG_BT_ATT_TX_COUNT buffers). The host waits without a limit for a
// free buffer when an application thread asks for one (att.c, bt_att_chan_create_pdu, K_FOREVER), so the adapter asks only when the count
// says that one is free. One buffer is always left for the host's own answers.
//
// The host reports a sent buffer only while its connection lasts (att.c, att_on_sent_cb), so a connection that ends gives back all of its
// buffers at once with Restart(). Each buffer carries the generation of its connection in a tag. A report that comes late, after another
// connection has taken the index, changes nothing.
//
// The state is static: there is one host, and the server and the client of the adapter use the same counts.
template<uint8 Connections, uint16 Buffers>
class BleTransmitBudget {
	static_assert(Buffers >= 2, "VHAL BLE: CONFIG_BT_ATT_TX_COUNT must be at least 2. One buffer is kept for the host's own answers, so nothing else would fit");
	static_assert(sizeof(uintptr_t) >= 4, "VHAL BLE: the tag of a buffer holds an 8-bit connection index and a 16-bit generation");


private:
	static inline uint16 held[Connections] = {};
	static inline uint16 generations[Connections] = {};


public:
	// Takes one buffer for the connection and sets its tag. False when only the host's buffer is left.
	static bool Take(BleAdapter::ConnectionHandle connection, void *&tag) {
		if (connection >= Connections) {
			return false;
		}

		System::CriticalSection(true);
		uint32 total = 0U;
		for (uint16 count : held) {
			total += count;
		}

		bool taken = total + 1U < Buffers;
		if (taken) {
			held[connection]++;
			tag = reinterpret_cast<void *>((static_cast<uintptr_t>(generations[connection]) << 8U) | connection);
		}

		System::CriticalSection(false);
		return taken;
	}


	// Gives the buffer of the tag back. A tag of a connection that has ended does nothing.
	static void Give(void *tag) {
		uintptr_t value = reinterpret_cast<uintptr_t>(tag);
		uint8 connection = static_cast<uint8>(value & 0xFFU);
		uint16 generation = static_cast<uint16>(value >> 8U);
		if (connection >= Connections) {
			return;
		}

		System::CriticalSection(true);
		if (generations[connection] == generation && held[connection] > 0U) {
			held[connection]--;
		}

		System::CriticalSection(false);
	}


	// The connection of the index has ended or another one begins: all of its buffers are back.
	static void Restart(BleAdapter::ConnectionHandle connection) {
		if (connection >= Connections) {
			return;
		}

		System::CriticalSection(true);
		held[connection] = 0U;
		generations[connection]++;
		System::CriticalSection(false);
	}
};


// The one budget of this build, for the server and the client. A build without connections takes no buffer from it.
#if defined(CONFIG_BT_CONN)
using BleAttBudget = BleTransmitBudget<CONFIG_BT_MAX_CONN, CONFIG_BT_ATT_TX_COUNT>;
#else
using BleAttBudget = BleTransmitBudget<1, 2>;
#endif
