#pragma once
// The wire of the tests that run the protocols over two of our stacks: a SimulatedLink pair, and in the lossy run a FaultLink on each end with a
// loss of 1 % per frame in both directions. The clean run has no FaultLink in its path. The steps of the two sides call PollLinks(), so a frame
// that FaultLink holds back for reordering still leaves when no next frame comes.
#include "FaultLink.h"
#include "InterfaceTestSupport.h"
#include "SimulatedLink.h"
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>


using namespace InterfaceTest;


// The loss of the lossy run: 10 frames in 1000, in each direction, and no other fault.
inline constexpr uint16 lossPerThousand = 10U;


class OverStackWire {
private:
	SimulatedLink serverLink{ macA };
	SimulatedLink clientLink{ macB };
	FaultLink serverFaults;
	FaultLink clientFaults;
	bool lossy = false;


public:
	explicit OverStackWire(bool lossyRun) : serverFaults(serverLink, 0x2F6E2B1U), clientFaults(clientLink, 0x7A3D91U), lossy(lossyRun) {
		SimulatedLink::Connect(serverLink, clientLink);
		if (lossy) {
			FaultRates rates;
			rates.loss = lossPerThousand;
			serverFaults.SetSendRates(rates);
			serverFaults.SetReceiveRates(rates);
			clientFaults.SetSendRates(rates);
			clientFaults.SetReceiveRates(rates);
		}
	}


	OverStackWire(const OverStackWire&) = delete;
	OverStackWire& operator=(const OverStackWire&) = delete;


	// The link that the server stack runs on: the wire itself, or the FaultLink around it.
	EthernetLink& ServerSide() {
		if (lossy) {
			return serverFaults;
		}

		return serverLink;
	}


	EthernetLink& ClientSide() {
		if (lossy) {
			return clientFaults;
		}

		return clientLink;
	}


	// Sends the frames that FaultLink holds back for reordering, when no next frame has come. Does nothing on the clean run.
	void PollLinks() {
		if (lossy) {
			serverFaults.Poll();
			clientFaults.Poll();
		}
	}


	bool IsLossy() const {
		return lossy;
	}
};
