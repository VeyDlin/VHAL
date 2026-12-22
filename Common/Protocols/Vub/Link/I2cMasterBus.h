#pragma once
#include <VHAL.h>
#include <System/System.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/WaitFor.h>

namespace Vub {


// One master I2C port, shared by the VUB master links on it (I2cMasterLink.h), one link for each slave address. The port has one onComplete
// and one onError (Periphery/Adapter/I2cAdapter.h:110, :118), so the bus owns both: it runs one asynchronous transfer at a time, and gives
// the end of that transfer to the owner that started it.
//
// A start claims the bus for its owner, in a critical section, before the port's call. A port may end the transfer before the call
// returns (UartLink.h:140 says the same of its port), so the claim has to be set first. While a claim is held, every start returns busy.
// A port that refuses the call releases the claim and returns its status.
//
// The end comes in the port's interrupt, or on the ESP32 from its worker task. It takes the owner and releases the claim in a critical
// section, then calls the owner's completion outside it. An end with no claim is ignored. Completion is a function pointer with a void*
// owner, as Receiver.h does, so the bus makes no virtual call.
//
// Stuck. A link whose transfer runs past its deadline calls MarkStuck. The claim stays with no owner, so the late result is dropped, every
// start returns busy, and IsStuck reports it. The end of that transfer frees the bus. An application that has reset the port calls
// Recovered(), which frees a stuck bus at once (its precondition is below).
//
// Abandon is the owner leaving while its transfer runs (a link destroyed in that state). It marks the bus stuck, as MarkStuck does: an
// abandoned transfer that never ends would otherwise hold every link on the bus busy with no signal. The owner gets nothing, and the end
// of the transfer frees the bus.
//
// Recovered() precondition: the port has no transfer running. Its end has come, or the port was reset (Deinitialization() and
// SetParameters(), or the port's own reset). If it is broken, Recovered() clears the claim while the port still runs, and that transfer's
// end then reaches the next owner as its own result. The bus cannot tell the two ends apart.
//
// The port keeps the buffer it is given until the end, so the caller keeps it alive until then. While the bus lives, no other code uses the
// port's asynchronous calls. The bus must outlive the transfers it started: its destructor clears the port's callbacks, so an end that comes
// after it is lost.
//
// Hold. A driver that makes blocking calls on the port takes a hold first: Hold(timeoutMs) waits up to timeoutMs for the running transfer to
// end, then keeps the bus until the returned guard ends. The wait yields to other tasks and runs outside any critical section, so the
// transfer's end can come meanwhile. While a hold is kept, every start returns busy, and the end of a transfer that ran before it does not
// end it: only the guard does. A waiting hold blocks new starts, so a link that starts again at once after an end cannot keep the hold
// waiting. The hold is empty at once when the bus is stuck, and in an interrupt, where it does not wait. Holds do not
// nest: a second hold from the same task finds the bus held, waits its whole timeout and returns empty. A hold taken from the task that
// polls the links stops their deadlines for its wait, because the deadlines run only in Poll and Send (I2cMasterLink.h:184-190, :201-221).
// The guard must not outlive the bus, and the port must not be reset (Deinitialization() or SetParameters()) while a hold is kept.
template<typename Port>
class I2cMasterBus {
public:
	using Error = typename Port::Error;
	using Completion = void (*)(void* owner, Error error);


	// The guard of a hold. It holds the bus while it lives, and an empty guard holds nothing. It is move-only. Its bool conversion is only for
	// an lvalue, so a guard must have a name: if (auto hold = bus.Hold(timeoutMs); hold) keeps the hold through the body, and a temporary
	// in an if condition ends before the body.
	class HoldGuard {
	private:
		I2cMasterBus* bus = nullptr;


	public:
		HoldGuard() = default;


		HoldGuard(HoldGuard&& other) noexcept : bus(other.bus) {
			other.bus = nullptr;
		}


		// Releases the hold this guard holds, then takes the other's.
		HoldGuard& operator=(HoldGuard&& other) noexcept {
			if (this != &other) {
				Release();
				bus = other.bus;
				other.bus = nullptr;
			}

			return *this;
		}


		HoldGuard(const HoldGuard&) = delete;
		HoldGuard& operator=(const HoldGuard&) = delete;


		~HoldGuard() {
			Release();
		}


		explicit operator bool() const & {
			return bus != nullptr;
		}


		explicit operator bool() const && = delete;


		// Ends the hold early. A second call does nothing.
		void Release() {
			if (bus != nullptr) {
				bus->ReleaseHold();
				bus = nullptr;
			}
		}


	private:
		explicit HoldGuard(I2cMasterBus* holdBus) : bus(holdBus) {
		}


		friend I2cMasterBus;
	};


private:
	Port* port;
	volatile bool claimed = false;
	volatile bool stuck = false;
	volatile bool held = false;
	volatile uint8 waitingHolds = 0;
	void* claimOwner = nullptr;
	Completion claimCompletion = nullptr;


public:
	explicit I2cMasterBus(Port& masterPort) : port(&masterPort) {
		port->SetOnComplete([this]() {
			OnEnd(Error::None);
		});
		port->SetOnError([this](Error error) {
			OnEnd(error);
		});
	}


	// The port's callbacks capture this bus, so they are cleared with it.
	~I2cMasterBus() {
		port->SetOnComplete(nullptr);
		port->SetOnError(nullptr);
	}


	// The port's callbacks capture this bus, so it stays where it is.
	I2cMasterBus(const I2cMasterBus&) = delete;


	I2cMasterBus& operator=(const I2cMasterBus&) = delete;


	// A raw write, with addressSize 0: the command of a VUB I2C transaction is the first byte of bytes, not a register.
	ResultStatus StartWrite(void* owner, Completion completion, uint8 device, uint8* bytes, uint32 size) {
		if (!Claim(owner, completion)) {
			return ResultStatus::busy;
		}

		ResultStatus status = port->WriteByteArrayAsync(device, 0, 0, bytes, size);
		return SettleStart(status);
	}


	// A register read, with addressSize 1: the command is the register, a repeated START follows, then the read (I2cAdapter.md:168).
	ResultStatus StartRead(void* owner, Completion completion, uint8 device, uint8 command, uint8* data, uint32 size) {
		if (!Claim(owner, completion)) {
			return ResultStatus::busy;
		}

		ResultStatus status = port->ReadByteArrayAsync(device, command, 1, data, size);
		return SettleStart(status);
	}


	// Called by the owner whose transfer ran past its deadline. Returns true when the owner held the claim: the claim is then dropped and the
	// bus is stuck. Returns false when the owner did not hold it, because its end has already come (or the bus was recovered); the bus is
	// then unchanged, and the end is the owner's to take. The link uses the result to tell a real timeout from an end that arrived at the
	// deadline.
	bool MarkStuck(void* owner) {
		return DropOwner(owner);
	}


	// Called by an owner that leaves while its transfer runs. Returns true when the owner held the claim, which is then dropped, and the bus
	// is stuck after it, as after MarkStuck (see the header comment). Returns false when the owner did not hold it: nothing changes.
	bool Abandon(void* owner) {
		return DropOwner(owner);
	}


	bool IsStuck() const {
		return stuck;
	}


	// True while a claim or a hold is kept, whether the bus is stuck or not.
	bool Busy() const {
		return claimed || held;
	}


	// Frees a stuck bus. Precondition: the port has no transfer running, because its end came or the port was reset (Deinitialization() and
	// SetParameters(), or the port's own reset). If that is not so, a stale end can reach the next owner. On a bus that is not stuck it does
	// nothing.
	void Recovered() {
		System::CriticalSection(true);
		if (stuck) {
			ClearClaim();
		}

		System::CriticalSection(false);
	}


	// Keeps the bus for the caller until the returned guard ends. Waits up to timeoutMs for a running transfer to end, yielding to other tasks.
	// Returns an empty guard when the bus is still busy after the wait. Returns an empty guard at once when the bus is stuck, and at once when
	// the call is in an interrupt, where no wait runs.
	[[nodiscard]] HoldGuard Hold(uint32 timeoutMs) {
		if (System::IsInterrupt()) {
			return HoldGuard();
		}

		System::CriticalSection(true);
		waitingHolds = static_cast<uint8>(waitingHolds + 1U);
		System::CriticalSection(false);
		bool taken = false;
		auto tryTake = [this, &taken]() -> bool {
			System::CriticalSection(true);
			if (!claimed && !held) {
				held = true;
				taken = true;
			}

			bool done = taken || stuck;
			System::CriticalSection(false);
			return done;
		};
		WaitForYield(tryTake, timeoutMs);
		System::CriticalSection(true);
		waitingHolds = static_cast<uint8>(waitingHolds - 1U);
		System::CriticalSection(false);
		if (!taken) {
			return HoldGuard();
		}

		return HoldGuard(this);
	}


private:
	// Claims the bus for owner. Returns false while the bus is claimed or held, or while a hold is waiting.
	bool Claim(void* owner, Completion completion) {
		System::CriticalSection(true);
		if (claimed || held || waitingHolds != 0U) {
			System::CriticalSection(false);
			return false;
		}

		claimed = true;
		claimOwner = owner;
		claimCompletion = completion;
		System::CriticalSection(false);
		return true;
	}


	// Releases the claim when the port refused the start. An accepted start keeps it until the end.
	ResultStatus SettleStart(ResultStatus status) {
		if (status == ResultStatus::ok) {
			return status;
		}

		System::CriticalSection(true);
		ClearClaim();
		System::CriticalSection(false);
		return status;
	}


	// Runs in the port's interrupt, or on the ESP32 from the worker task. The owner's completion runs outside the critical section.
	void OnEnd(Error error) {
		void* owner = nullptr;
		Completion completion = nullptr;
		System::CriticalSection(true);
		if (claimed) {
			owner = claimOwner;
			completion = claimCompletion;
			ClearClaim();
		}

		System::CriticalSection(false);
		if (owner != nullptr && completion != nullptr) {
			completion(owner, error);
		}
	}


	// Takes the owner off the claim and marks the bus stuck, when owner holds it. Shared by MarkStuck and Abandon.
	bool DropOwner(void* owner) {
		bool dropped = false;
		System::CriticalSection(true);
		if (HoldsClaim(owner)) {
			claimOwner = nullptr;
			claimCompletion = nullptr;
			stuck = true;
			dropped = true;
		}

		System::CriticalSection(false);
		return dropped;
	}


	// True when owner holds the claim with an owner still attached. A stuck or abandoned claim has none.
	bool HoldsClaim(void* owner) const {
		return claimed && owner != nullptr && claimOwner == owner;
	}


	// The caller holds the critical section.
	void ClearClaim() {
		claimed = false;
		stuck = false;
		claimOwner = nullptr;
		claimCompletion = nullptr;
	}


	// Ends a hold. Only the guard calls it.
	void ReleaseHold() {
		System::CriticalSection(true);
		held = false;
		System::CriticalSection(false);
	}
};

}
