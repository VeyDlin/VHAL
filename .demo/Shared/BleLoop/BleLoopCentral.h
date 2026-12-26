#pragma once
// The central role of the BLE loop check. A round runs the eleven cases in order over one connection: the cases that need the link
// use it, and the last two cases connect again. Each case prints its numbers, then PASS or FAIL with the reason. Every wait has a limit,
// and a lost connection ends the wait of the case, so a round always goes on.
#include "BleLoopBoard.h"
#include "BleLoopReason.h"
#include "BleLoopService.h"
#include <Adapter/BleAdapter.h>
#include <OS/Event.h>
#include <OS/Thread.h>
#include <Utilities/Console/Console.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <span>


namespace BleLoop {


// The limits of the waits. The board uses the defaults; a host test gives shorter ones.
struct Timeouts {
	uint32 scanMs = 15000U;
	uint32 connectMs = 10000U;
	uint32 operationMs = 5000U;
	uint32 arrivalMs = 10000U;

	// A connection attempt has its own timeout, connectMs, and the wait for its event runs this much longer.
	uint32 connectGraceMs = 2000U;

	// The time a new link must stay up before the case takes it as made.
	uint32 settleMs = 300U;
	uint32 roundPauseMs = 10000U;
};


class Central {
public:
	// The cases of the last round that RunRound() ran, by their result.
	struct RoundCounts {
		uint32 passed = 0U;
		uint32 failed = 0U;
		uint32 skipped = 0U;
	};


private:
	// The one bit of the wake-up event. The flags that the callbacks set are the facts; the bit only wakes a waiting case, which checks
	// its flag again.
	static constexpr OS::tEventBits wakeBit = 0x1U;

	static constexpr std::size_t maxArrivals = 256U;
	static constexpr std::size_t remoteCount = 9U;
	static constexpr std::size_t descriptorCount = 4U;
	static constexpr std::size_t constantIndex = 0U;
	static constexpr std::size_t refreshedIndex = 1U;
	static constexpr std::size_t longIndex = 2U;
	static constexpr std::size_t valueIndex = 3U;
	static constexpr std::size_t commandIndex = 4U;
	static constexpr std::size_t fastWriteIndex = 5U;
	static constexpr std::size_t notifyIndex = 6U;
	static constexpr std::size_t indicateIndex = 7U;
	static constexpr std::size_t statusIndex = 8U;

	// The stack of a thread below this many bytes unused fails the last case.
	static constexpr uint32 minimumUnusedStackBytes = 512U;

	// The time of a retry of a write without response that the stack refused with busy or outOfMemory.
	static constexpr uint32 refusalSleepMs = 1U;

	BleAdapter& adapter;
	Console& console;
	Timeouts timeouts;
	OS::Event events { std::chrono::milliseconds(0), OS::Event::defaultMask };

	// Set by the callbacks in the host task, and read by a case after its wait.
	std::atomic<bool> linkUp { false };
	std::atomic<bool> connectEnded { false };
	std::atomic<bool> scanFound { false };
	std::atomic<bool> nameSeen { false };
	std::atomic<bool> serviceSeen { false };
	std::atomic<bool> operationDone { false };
	std::atomic<bool> afterUnsubscribe { false };
	std::atomic<uint32> arrivalTotal { 0U };
	std::atomic<uint32> securityChanges { 0U };
	std::atomic<uint32> securityAtCompletion { 0U };
	ResultStatus operationStatus = ResultStatus::ok;
	uint16 operationCount = 0U;
	BleAdapter::ConnectionHandle link = BleAdapter::invalidConnection;
	BleAdapter::Address peer;
	BleAdapter::Address nameFrom;
	BleAdapter::Address serviceFrom;
	uint32 connectEvents = 0U;
	uint32 disconnectEvents = 0U;
	std::atomic<uint32> arrivalOverflow { 0U };
	uint32 strayArrivals = 0U;
	uint32 arrivalValues[maxArrivals] = {};
	uint16 arrivalSizes[maxArrivals] = {};
	bool arrivalIndications[maxArrivals] = {};

	// The remote objects of discovery. The characteristics must stay alive while they are subscribed, so they are members.
	BleAdapter::RemoteService remoteService;
	std::array<BleAdapter::RemoteCharacteristic, remoteCount> remote;
	std::array<BleAdapter::RemoteDescriptor, descriptorCount> descriptors;

	// The protected service, which the protected case discovers only when the peripheral has it.
	BleAdapter::RemoteService protectedService;
	BleAdapter::RemoteCharacteristic protectedRemote;
	std::array<BleAdapter::RemoteDescriptor, 2U> protectedDescriptors;

	// The status of the peripheral when the link was first discovered. The connections and disconnections after it are compared with the
	// central's own count.
	Status baseline;

	// The buffers of the operations. A buffer stays here until its operation has completed, even when the wait has ended.
	uint8 readBuffer[longValueSize] = {};
	uint8 statusBuffer[sizeof(Status)] = {};
	uint8 writeBuffer[fastWriteSize] = {};
	uint8 valueBuffer[numberSize] = {};
	uint8 longWriteBuffer[numberSize * 2U] = {};
	uint8 commandBuffer[sizeof(Command)] = {};
	uint8 constantBuffer[sizeof(constantText)] = {};

	uint32 passCount = 0U;
	uint32 failCount = 0U;
	uint32 skipCount = 0U;
	RoundCounts lastRound;
	uint32 linksLostRound = 0U;
	uint32 roundsRun = 0U;
	uint32 roundsClean = 0U;
	uint32 attemptsRepeated = 0U;
	uint32 linksLost = 0U;
	std::atomic<uint32> connectionsMade { 0U };

	// What a case needs to know about the link: the steps it has run, whether an operation found the link gone, whether the case needs the
	// link, and whether the link was up when the case began.
	uint32 caseSteps = 0U;
	bool linkLost = false;
	bool linkNeeded = false;
	bool linkUpAtStart = false;

	// Set when the case itself drops the link, so that the end of the link is not taken for a loss.
	bool linkDropped = false;


	// Waits until the condition holds, or until the limit has passed. Returns false at the limit. A signal of the host task wakes the wait,
	// and the condition is checked again after each wake.
	template<typename Condition>
	bool Await(Condition condition, uint32 limitMs) {
		uint32 deadline = BleLoopBoard::NowMs() + limitMs;
		while (!condition()) {
			uint32 remaining = deadline - BleLoopBoard::NowMs();
			if (static_cast<int32>(remaining) <= 0) {
				return false;
			}

			events.WaitFor(std::chrono::milliseconds(remaining), wakeBit);
		}

		return true;
	}


public:
	Central(BleAdapter& bleAdapter, Console& consoleOutput, const Timeouts& limits);
	Central(const Central&) = delete;
	Central& operator=(const Central&) = delete;


	// Sets the callbacks and starts the radio as a central. Call it from a thread, since the start waits for the host.
	ResultStatus Start();


	// Starts the radio, then runs the rounds for ever, with a pause after each one. It does not return.
	void Run(const OS::IThread& self);


	// Runs the eleven cases once and prints RESULT.
	void RunRound(const OS::IThread& self, uint32 round);


	// The result of the round that RunRound() ran last.
	RoundCounts LastRound() const;


private:
	void Pass(const char* name);
	void Pass(const char* name, const Reason& detail);
	void Skip(const char* name, const char* reason);
	bool DiscoverProtected(Reason& reason);
	bool AwaitPeripheralDone(const Status& before, Reason& reason);
	void Fail(const char* name, const Reason& reason);
	void BeginOperation();
	ResultStatus Complete(ResultStatus started, uint32 limitMs);
	bool Expect(ResultStatus status, const char* what, Reason& reason);
	enum class Attempt { attached, refused, silent, rejected };
	Attempt AttachOnce(Reason& reason);
	void BeginCase(bool needsLink);
	bool Reconnect(Reason& reason);
	bool RequireLink(Reason& reason);
	bool DiscoverSubscribable(Reason& reason);
	void EnsureDisconnected();
	bool FindPeer(Reason& reason);
	bool Attach(Reason& reason);
	bool DropLink(Reason& reason);
	bool Discover(Reason& reason);
	bool ReadValue(std::size_t index, std::span<uint8> buffer, uint16& count, Reason& reason);
	bool ReadStatus(Status& out, Reason& reason);
	bool WriteCommand(uint32 operation, uint32 count, Reason& reason);
	void Release(BleAdapter::RemoteCharacteristic& characteristic);
	bool CheckArrivals(uint32 expected, bool indication, Reason& reason);
	void OnEvent(BleAdapter::Event event, BleAdapter::ConnectionHandle connection);
	void OnScanResult(const BleAdapter::ScanResult& result);
	void OnArrival(std::span<const uint8> value, bool indication);
	void OnCompletion(ResultStatus status);
	void OnCount(ResultStatus status, uint16 count);
	void CaseScan();
	void CaseConnect();
	void CaseDiscover();
	void CaseRead();
	void CaseWrite();
	void CaseWriteWithoutResponse();
	void CaseNotify();
	void CaseIndicate();
	void CaseUnsubscribe();
	void CaseDisconnect();
	void CaseConnections(const OS::IThread& self);
	void ClearArrivals();
	void CaseProtected();
};


}
