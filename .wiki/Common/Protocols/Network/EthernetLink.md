# Ethernet Link Contract

`EthernetLink` is the contract for a part that moves whole Ethernet frames: a MAC with its PHY, a Wi-Fi chip that hands frames over, or USB CDC-NCM. Code written against `EthernetLink&` sends and receives frames, reads the link state and its MAC, and runs over any of them. The TCP/IP stack sits on this contract; the socket contract (`SocketAdapter`) is for parts that run their own stack.

Header: `#include <Protocols/Network/EthernetLink.h>`. `MacAddress` is the one of [NetworkTypes.h](../../../../Periphery/Adapter/Utilities/NetworkTypes.h).

## Frames

The link carries Ethernet II frames without the FCS, 14 to `GetMtu() + 14` bytes. `GetMtu()` is 1500 for Ethernet; `EthernetLink::MaxFrameSize` is the default 1514.

| Method | Contract |
|---|---|
| `SendFrame(frame)` | Copies the frame, so the caller reuses its buffer as soon as the call returns. `ok`; `invalidParameter` for a frame outside the size limits; `notReady` while the link is down or not started; `busy` when the link has no room |
| `PeekFrame()` | The oldest received frame as a view into the link's buffer, or an empty span when none waits |
| `ReleaseFrame(frame)` | Gives the view back and removes the frame: `ok`, `notFound` when no frame waits or the link discarded it, `invalidParameter` when `frame` is not the outstanding view |

A received frame is not copied. `PeekFrame()` returns a view into the link's own storage, the caller reads it, and `ReleaseFrame()` gives the buffer back. The link must not overwrite or reuse those bytes until the release, so a MAC can lend a DMA descriptor, a Wi-Fi driver a chip buffer, and CDC-NCM a receive-queue slot. A link that cannot lend a buffer copies the frame into one of its own and returns a view of that; the caller cannot tell.

One frame is outstanding at a time: a second `PeekFrame()` returns the same view. A link that goes down may discard the outstanding frame; `ReleaseFrame()` then returns `notFound`.

```cpp
#include <Protocols/Network/EthernetLink.h>
#include <algorithm>
#include <array>
#include <span>


// A link with one buffer: a frame is received until it is released, and the view points at the link's storage.
class OneFrameLink : public EthernetLink {
private:
	MacAddress mac{};
	bool up = false;
	bool held = false;
	std::size_t length = 0;
	std::array<uint8, EthernetLink::MaxFrameSize> storage{};
	LinkStateDelegate stateHandler{};


public:
	MacAddress GetMacAddress() const override {
		return mac;
	}

	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}

	bool IsLinkUp() const override {
		return up;
	}

	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		stateHandler = handler;
		return ResultStatus::ok;
	}

	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (!up) {
			return ResultStatus::notReady;
		}

		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		std::copy(frame.begin(), frame.end(), storage.begin());
		length = frame.size();
		held = true;
		return ResultStatus::ok;
	}

	std::span<const uint8> PeekFrame() override {
		if (!held) {
			return {};
		}

		return std::span<const uint8>(storage.data(), length);
	}

	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		if (!held) {
			return ResultStatus::notFound;
		}

		if (frame.data() != storage.data() || frame.size() != length) {
			return ResultStatus::invalidParameter;
		}

		held = false;
		return ResultStatus::ok;
	}
};
```

## State and Context

`IsLinkUp()` is true while the link can carry frames now. `SetLinkStateHandler()` installs a `Callback::Delegate<void(bool)>` that runs on every change with the new state. The handler runs in the link's context, which may be an interrupt: it may only record the state or signal a thread, and must not block, allocate, or call the link.

An implementation may, in interrupt context, record the event, change the state and call the state handler. It must not deliver or copy frames, or call the application in any other way from an interrupt. `SendFrame()`, `PeekFrame()`, `ReleaseFrame()` and `SetLinkStateHandler()` are thread-context calls.

The contract does not drive the hardware. A link with a task of its own needs nothing from the application; a link that polls (a PHY, a DMA ring) offers its own `Process()` that the application calls from its loop. USB CDC-NCM is driven by `UsbDevice::Process()`.

## Service

`SetServiceHandler()` installs a `Callback::Delegate<void()>` that the link calls when the thread that uses it has work: a received frame waits, the link has come up, or the link's own driver call has work. A link that is driven by `Process()` (USB CDC-NCM) calls the handler at each event that `Process()` must act on. The base class answers `notSupported`, so a link without a service handler compiles and runs as before, and its thread polls it. An empty delegate removes the handler.

The handler runs in any context, an interrupt included, and inside `SendFrame()`. It only signals a thread: it calls nothing of the link and nothing of the stack. It may run more often than needed, and one call may stand for several events. It never runs too seldom: when the thread has made its pass (the driver call, then taking every frame) and sleeps, the next event calls it.

Installing follows `SetLinkStateHandler()`: before the link starts. A link that is running may answer `busy`; NCM does so once the function is configured. Work that waits when the handler is installed is not announced, so the caller makes one pass after installing.

`Interface::SetServiceHandler()` passes the handler to the link, and `Interface::HasFrame()` says whether a frame waits, without taking it. The [TCP/IP interface](TcpIp/Readme.md) does not call the handler itself.

## Writing a Link That Serves a Thread

A thread that uses a link sleeps when it has no work, so the link must wake it. The link does that with the service handler and nothing else. The rules are these:

- The handler is called after the link has recorded the event: the thread reads what the event recorded, so the record comes first.
- An interrupt records the event, and may call the handler. It does not read, copy or release a frame, and it does not call the link. The thread takes the frame in `PeekFrame()` and gives it back in `ReleaseFrame()`.
- The handler may run more often than needed. Each event must call it at least once, so a link never leaves a frame waiting with no call.
- A link with no service handler still works: its thread polls it every `pollIntervalMs`. Nothing else changes.

The example is a MAC with a receive interrupt. The DMA writes a frame into `rxBuffer`. The interrupt stores the length and calls the handler. The thread then sees the frame in `PeekFrame()`. The register code of the driver is not shown; the three helpers are its own.

```cpp
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <span>


// A MAC with a receive interrupt. The DMA writes a received frame into rxBuffer, and the interrupt only records its length and signals the
// thread.
class MacLink : public EthernetLink {
public:
	// Called from the receive interrupt of the MAC. It records the length, then calls the handler, so the thread sees the length when it wakes.
	void OnReceiveInterrupt() {
		rxLength.store(ReceivedLength());
		if (serviceHandler) {
			serviceHandler();
		}
	}


	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return linkUp;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		if (started) {
			return ResultStatus::busy;
		}

		linkStateHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		if (started) {
			return ResultStatus::busy;
		}

		serviceHandler = handler;
		return ResultStatus::ok;
	}


	// Starts the MAC: the service handler must be installed before this call.
	void Start() {
		started = true;
		EnableReceiveInterrupt();
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (!linkUp) {
			return ResultStatus::notReady;
		}

		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		std::copy(frame.begin(), frame.end(), txBuffer.begin());
		StartTransmit(frame.size());
		return ResultStatus::ok;
	}


	// The frame that the interrupt recorded. It is valid until ReleaseFrame() gives it back.
	std::span<const uint8> PeekFrame() override {
		return std::span<const uint8>(rxBuffer.data(), rxLength.load());
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		std::size_t length = rxLength.load();
		if (length == 0U) {
			return ResultStatus::notFound;
		}

		if (frame.data() != rxBuffer.data() || frame.size() != length) {
			return ResultStatus::invalidParameter;
		}

		rxLength.store(0U);
		ReturnBufferToDma();
		return ResultStatus::ok;
	}


private:
	// The driver's register code, not shown here.
	std::size_t ReceivedLength() const;
	void EnableReceiveInterrupt();
	void StartTransmit(std::size_t length);
	void ReturnBufferToDma();


	MacAddress mac{};
	bool linkUp = false;
	bool started = false;
	LinkStateDelegate linkStateHandler{};
	ServiceDelegate serviceHandler{};
	std::array<uint8, EthernetLink::MaxFrameSize> rxBuffer{};
	std::array<uint8, EthernetLink::MaxFrameSize> txBuffer{};
	std::atomic<std::size_t> rxLength{ 0U };
};
```

The thread that uses the link is the one that polls it: in the TCP/IP stack that is the runner's thread, which calls `Poll()` and takes every frame that waits.

## Implementations

| Link | Receive view | State |
|---|---|---|
| MAC with a PHY | an RX DMA buffer; `ReleaseFrame()` returns its descriptor to the ring | polled from the PHY in its `Process()` |
| Wi-Fi chip that moves frames | the driver's buffer; `ReleaseFrame()` frees the slot | reported by the driver task |
| USB CDC-NCM | a receive-queue slot; `ReleaseFrame()` pops it | `dataPathActive && linkUp`; changes from the USB interrupt and from `SetLinkUp()` |

`NcmFunction` implements the contract; the [NCM page](../Usb/Class/Cdc/NcmFunction.md) lists its methods. The USBNetwork demo uses it through `EthernetLink&`. The host test of the contract is `TestEthernetLink` on the loopback link, under `./test.cmd Network`.
