#pragma once
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/Callback/Delegate.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// An Ethernet link: a part that moves whole Ethernet frames. A MAC with its PHY, a Wi-Fi chip that hands frames over and USB CDC-NCM
// are links, so code written against EthernetLink& runs over any of them. The link carries Ethernet II frames without the FCS, 14
// to GetMtu() + 14 bytes. It does not interpret them and keeps no addresses of its own beyond its MAC.
//
// Frames in and out. SendFrame() copies the frame, so the caller reuses its buffer as soon as the call returns. A received frame is
// handed over as a view into the link's buffer: PeekFrame() returns the bytes, the caller reads them, and ReleaseFrame() gives the
// buffer back. The link must not overwrite or reuse those bytes until ReleaseFrame() returns, so the caller reads the frame without
// copying it. One frame is outstanding at a time: a PeekFrame() while one is outstanding returns the same view. A link that cannot
// lend a buffer copies the frame into one of its own and returns a view of that; the caller cannot tell the two apart.
//
// Link state. IsLinkUp() is true while the link can carry frames now, and false while it is stopped, not opened or down. The state
// handler installed with SetLinkStateHandler() runs when that value changes, with the new state. It runs in the link's context,
// which may be an interrupt: it must only record the state or signal a thread, and must not block, allocate, or call the methods of
// the link. The same rule holds for a link that reports from its interrupt: it may record events, change the state and call the
// handler, and nothing else: it must not deliver frames, copy frames, or call the application in any other way.
//
// Service. A link with work for the thread that uses it (a received frame waits, the link has come up, or its own driver call has work)
// calls the handler installed with SetServiceHandler(). The handler may run in any context, an interrupt included, and inside SendFrame(),
// so it only signals a thread: it calls nothing of the link and nothing of the stack. It may run more often than needed, and one call may
// stand for several events.
// It never runs too seldom: when the thread has made its pass (the driver call, then taking every frame) and sleeps, the next event
// calls it. Work that waits when the handler is installed is not announced, so the caller makes one pass after installing.
//
// Context. SendFrame(), PeekFrame(), ReleaseFrame(), SetLinkStateHandler() and SetServiceHandler() run in thread context. The contract
// does not drive the hardware: a link with a task of its own needs nothing from the application, and a link that polls (a PHY, a DMA
// ring) offers its own Process() that the application calls from its loop. USB CDC-NCM is driven by UsbDevice::Process().
class EthernetLink {
public:
	static constexpr uint16 DefaultMtu = 1500;
	static constexpr std::size_t FrameHeaderSize = 14;
	static constexpr std::size_t MinFrameSize = FrameHeaderSize;
	static constexpr std::size_t MaxFrameSize = DefaultMtu + FrameHeaderSize;

	// Runs in the link's context, which may be an interrupt. See the class comment.
	using LinkStateDelegate = Callback::Delegate<void(bool)>;

	// Asks the link's thread for a pass. See the service paragraph of the class comment.
	using ServiceDelegate = Callback::Delegate<void()>;


	// The address the link sends from. A link that has none reports a zero address.
	virtual MacAddress GetMacAddress() const = 0;

	// The largest payload the link carries, without the 14-byte header: 1500 for Ethernet.
	virtual uint16 GetMtu() const = 0;

	// True while the link can carry frames.
	virtual bool IsLinkUp() const = 0;

	// Installs the state handler. Call it before the link starts; a link that is already running may refuse with busy.
	virtual ResultStatus SetLinkStateHandler(LinkStateDelegate handler) = 0;

	// Installs the service handler, or removes it with an empty delegate. The rules are those of SetLinkStateHandler(). A link that does
	// not have it answers notSupported, which is this base's answer, and the thread that uses the link polls it.
	virtual ResultStatus SetServiceHandler(ServiceDelegate) {
		return ResultStatus::notSupported;
	}

	// Copies one frame into the link. Thread context. ok; invalidParameter for a frame outside 14 to GetMtu() + 14 bytes;
	// notReady while the link is down or not started; busy when the link has no room for the frame.
	virtual ResultStatus SendFrame(std::span<const uint8> frame) = 0;

	// The oldest received frame, in the link's buffer, or an empty span when none waits. Thread context. The bytes stay valid until
	// ReleaseFrame() takes the view back, or until the link goes down; a link that goes down may discard an outstanding frame.
	virtual std::span<const uint8> PeekFrame() = 0;

	// Gives a view from PeekFrame() back and removes the frame. Thread context. ok when frame is the outstanding view; notFound
	// when no frame waits, or the link discarded it since PeekFrame(); invalidParameter when frame is not the outstanding view.
	virtual ResultStatus ReleaseFrame(std::span<const uint8> frame) = 0;


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a link through its base. A link's destructor is public.
	~EthernetLink() = default;
};
