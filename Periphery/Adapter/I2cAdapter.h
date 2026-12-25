#pragma once
#include "IAdapter.h"
#include <Utilities/Callback/Function.h>
#include <Utilities/Time/WaitFor.h>
#include <chrono>
#include <span>
#include <type_traits>

#define VHAL_I2C_ADAPTER


template<typename HandleType>
class I2cAdapter: public IAdapter {
public:
	enum class DutyCycle { D2, D16_9 };
	enum class AddressingMode { B7, B10 };
	enum class Mode { Master, Slave };
	enum class Speed:uint16 {
		Low = 10,
		Standard = 100,
		Fast = 400,
		FastPlus = 1000
	};

	enum class Error { None, SlaveAddressMatch, Busy, ArbitrationLost, OverUnderRun, AcknowledgeFailure, MisplacedStartStop };


	struct Parameters {
		Speed speed = Speed::Standard;
		Mode mode = Mode::Master;
		AddressingMode addressingMode = AddressingMode::B7;
		uint8 slaveAddress = 0;
		DutyCycle dutyCycle = DutyCycle::D2;
		bool analogFilter = false;
		uint8 digitalFilter = 0;
		bool clockStretching = true;
		uint8 riseTimeNs = 100;
		uint8 fallTimeNs = 10;
	};



protected:
	HandleType *i2cHandle = nullptr;
	Parameters parameters;

	uint32 inputBusClockHz = 0;

	uint32 timeout = 1000;

	// Written by the interrupt and read by Await, so it is volatile: every read reaches memory.
	volatile ResultStatus state = ResultStatus::ready;

	uint16 deviceAddress = 0;

	uint16 registerAddress = 0; 
	uint8 registerAddressSize = 0;

	uint32 rxDataNeed = 0;
	uint32 rxDataCounter = 0;
	uint8 *rxDataPointer = nullptr;

	uint32 txDataNeed = 0;
	uint32 txDataCounter = 0;
	uint8 *txDataPointer = nullptr;





public:
	Callback::Function<void(uint8 data)> onSlaveRead;
	Callback::Function<uint8()> onSlaveWrite;
	Callback::Function<void()> onSlaveEndTransfer;
	Callback::Function<void(Error errorType)> onError;
	Callback::Function<void()> onComplete;
	Callback::Function<void(bool isRead)> onSlaveAddressMatch;
	Callback::Function<void(bool wasRead)> onSlaveStop;
	// TODO: [VHAL] [I2C] [ADAPTER] [ADD] Add CheckDevice and ScanAsync


public:
	I2cAdapter() = default;

	I2cAdapter(HandleType *i2c, uint32 busClockHz):i2cHandle(i2c), inputBusClockHz(busClockHz) { }


	// Replaces onSlaveRead while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnSlaveRead(Callback::Function<void(uint8 data)> handler) {
		System::CriticalSection(true);
		onSlaveRead = handler;
		System::CriticalSection(false);
	}


	// Replaces onSlaveWrite while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnSlaveWrite(Callback::Function<uint8()> handler) {
		System::CriticalSection(true);
		onSlaveWrite = handler;
		System::CriticalSection(false);
	}


	// Replaces onSlaveEndTransfer while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnSlaveEndTransfer(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onSlaveEndTransfer = handler;
		System::CriticalSection(false);
	}


	// Replaces onError while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnError(Callback::Function<void(Error errorType)> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}


	// Replaces onComplete while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnComplete(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onComplete = handler;
		System::CriticalSection(false);
	}


	// Replaces onSlaveAddressMatch while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnSlaveAddressMatch(Callback::Function<void(bool isRead)> handler) {
		System::CriticalSection(true);
		onSlaveAddressMatch = handler;
		System::CriticalSection(false);
	}


	// Replaces onSlaveStop while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnSlaveStop(Callback::Function<void(bool wasRead)> handler) {
		System::CriticalSection(true);
		onSlaveStop = handler;
		System::CriticalSection(false);
	}


	// Contract: a port returns busy while a slave listen is armed, or a hold or a replay is pending. The listen owns the port until it
	// stops.
	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	virtual void SetTimeout(uint32 time) {
		timeout = time;
	}


	// Sets the time-out in milliseconds. A negative duration, or one above the 32-bit range, is refused with invalidParameter, and the
	// time-out stays as it was.
	ResultStatus SetTimeout(std::chrono::milliseconds duration) {
		if(duration.count() < 0 || static_cast<uint64>(duration.count()) > maxUint32Value) {
			return ResultStatus::invalidParameter;
		}

		timeout = static_cast<uint32>(duration.count());
		return ResultStatus::ok;
	}


	// Waits until the transfer ends, for at most the timeout set by SetTimeout. Returns timeout when it does not end in time. A timeout
	// does not stop the transfer: the state stays busy until the interrupt completes it, and the next Await sees that completion.
	virtual ResultStatus Await() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// TODO: [VHAL] [I2C] [ADAPTER] [ADD] add slave listen
		return AwaitState([this]() -> ResultStatus {
			return state;
		});
	}


	// Turns the slave listen on or off. The misspelt SetSlaveLiisten is deprecated and forwards here.
	ResultStatus SetSlaveListen(bool mode) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		auto status = mode ? StartSlaveListen() : StopSlaveListen();
		// TODO: [VHAL] [I2C] [ADAPTER] [WTF] add?
		//if(status == ResultStatus::ok) {
		//	continuousAsyncRxMode = mode;
		//}
		return status;
	}


	[[deprecated("use SetSlaveListen")]] ResultStatus SetSlaveLiisten(bool mode) {
		return SetSlaveListen(mode);
	}


	// True when the port can hold the bus after an address match (HoldSlave). A port that cannot stretch the clock returns false.
	virtual bool SupportsSlaveHold() const {
		return false;
	}


	// Valid only inside onSlaveAddressMatch. The port acknowledges the address, keeps SCL low after the callback returns, and does
	// not go on with the transfer until ReleaseSlave. Outside the callback it returns busy. A port with no hold returns notSupported
	// both inside the callback and outside it.
	virtual ResultStatus HoldSlave() {
		return ResultStatus::notSupported;
	}


	// Called from a thread. Lets a held transfer go on: the port runs its address-match step again, so onSlaveAddressMatch is called
	// a second time for the same match, and that call can serve it. Outside a held transfer it returns ok and does nothing, on every
	// adapter that implements slave mode, whatever its current mode. This base version, used by an adapter with no slave mode at all,
	// returns notSupported.
	virtual ResultStatus ReleaseSlave() {
		return ResultStatus::notSupported;
	}



	// Contract: every master call (blocking and asynchronous, probe and scan) returns busy while the port is in slave mode, and
	// touches no register.
	virtual ResultStatus CheckDevice(uint8 deviceAddress, uint16 repeat = 1) = 0;
	virtual ResultStatus CheckDeviceAsync(uint8 deviceAddress, uint16 repeat = 1) = 0;

	virtual Result<uint8> Scan(uint8 *listBuffer, uint8 size) = 0;
	virtual Result<uint8> ScanAsync(uint8 *listBuffer, uint8 size) = 0;

	virtual void IrqEventHandler() = 0;
	virtual void IrqErrorHandler() = 0;

	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) = 0;
	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) = 0;

	virtual ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) = 0;
	virtual ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) = 0;



	// The width of a value is its type: a bare int is refused, see WidthIsSpelledOut. The address is one byte or two, see
	// AddressWidthIsSpelledOut, so Write<uint8>(device, uint8{0x10}, 0x55) is the form for an int value.
	template <WidthIsSpelledOut DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus Write(uint8 device, AddressType address, DataType data) {
		return WriteValue<DataType>(device, address, data);
	}


	// The explicit form, for a value of type int: Write<int32>(device, uint8{0x10}, value).
	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus Write(uint8 device, AddressType address, std::type_identity_t<DataType> data) {
		return WriteValue<DataType>(device, address, data);
	}


	// Writes buffer.size() bytes after the register address. A buffer longer than 32 bits is refused with outOfRange and nothing is sent.
	template <AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteArray(uint8 device, AddressType address, std::span<const uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return WriteByteArray(device, address, sizeof(AddressType), const_cast<uint8*>(buffer.data()), static_cast<uint32>(buffer.size()));
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteArray(uint8 device, AddressType address, DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArray(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteArray(uint8 device, AddressType address, const DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArray(device, address, sizeof(AddressType), const_cast<uint8*>(reinterpret_cast<const uint8*>(buffer)), sizeof(DataType) * size);
	}


	// Reads buffer.size() bytes after the register address. A buffer longer than 32 bits is refused with outOfRange and nothing is read.
	template <AddressWidthIsSpelledOut AddressType>
	inline ResultStatus ReadArray(uint8 device, AddressType address, std::span<uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return ReadByteArray(device, address, sizeof(AddressType), buffer.data(), static_cast<uint32>(buffer.size()));
	}


	// Receives one value through a pointer, as ReadArray(device, address, buffer, 1) does. A C array is refused below.
	template <typename Pointer, AddressWidthIsSpelledOut AddressType>
	requires std::is_pointer_v<std::remove_cvref_t<Pointer>>
	inline ResultStatus ReadArray(uint8 device, AddressType address, Pointer&& buffer) {
		return ReadArray(device, address, buffer, 1U);
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus ReadArray(uint8 device, AddressType address, DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ReadByteArray(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	// A C array needs its count, so that the number of bytes is written: ReadArray(device, address, std::span(buffer)) reads the whole
	// array, and ReadArray(device, address, buffer, 1) reads one element. The call is refused at compile time.
	template <typename Array, AddressWidthIsSpelledOut AddressType>
	requires std::is_array_v<std::remove_reference_t<Array>>
	inline ResultStatus ReadArray(uint8 device, AddressType address, Array&&) {
		static_assert(std::is_same_v<Array, void>, "I2cAdapter::ReadArray: a C array needs its count. Write ReadArray(device, address, std::span(buffer)) for the whole array, or ReadArray(device, address, buffer, 1) for one element");
		return ResultStatus::invalidParameter;
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline Result<DataType> Read(uint8 device, AddressType address) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		DataType data;
		return Result<DataType>::Capture(
			ReadByteArray(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(&data), sizeof(DataType)), data
		);
	}



	// ---------------



	// Starts writing data. The port sends the bytes of data after this call returns, so the caller keeps data unchanged until the
	// transfer has ended (the error or complete callback). A temporary cannot bind to the reference, so it is refused at compile
	// time. The width of a value is its type: a bare int is refused, see WidthIsSpelledOut.
	template <WidthIsSpelledOut DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteAsync(uint8 device, AddressType address, DataType &data) {
		return WriteValueAsync<DataType>(device, address, data);
	}


	// The explicit form, for a value of type int: WriteAsync<int32>(device, uint8{0x10}, value). The same contract as above.
	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteAsync(uint8 device, AddressType address, std::type_identity_t<DataType> &data) {
		return WriteValueAsync<DataType>(device, address, data);
	}


	// Starts writing buffer.size() bytes after the register address. A buffer longer than 32 bits is refused with outOfRange.
	template <AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteArrayAsync(uint8 device, AddressType address, std::span<const uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return WriteByteArrayAsync(device, address, sizeof(AddressType), const_cast<uint8*>(buffer.data()), static_cast<uint32>(buffer.size()));
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteArrayAsync(uint8 device, AddressType address, DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArrayAsync(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus WriteArrayAsync(uint8 device, AddressType address, const DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArrayAsync(device, address, sizeof(AddressType), const_cast<uint8*>(reinterpret_cast<const uint8*>(buffer)), sizeof(DataType) * size);
	}



	// Starts reading buffer.size() bytes after the register address. A buffer longer than 32 bits is refused with outOfRange.
	template <AddressWidthIsSpelledOut AddressType>
	inline ResultStatus ReadArrayAsync(uint8 device, AddressType address, std::span<uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return ReadByteArrayAsync(device, address, sizeof(AddressType), buffer.data(), static_cast<uint32>(buffer.size()));
	}


	// Starts receiving one value through a pointer, as ReadArrayAsync(device, address, buffer, 1) does. A C array is refused below.
	template <typename Pointer, AddressWidthIsSpelledOut AddressType>
	requires std::is_pointer_v<std::remove_cvref_t<Pointer>>
	inline ResultStatus ReadArrayAsync(uint8 device, AddressType address, Pointer&& buffer) {
		return ReadArrayAsync(device, address, buffer, 1U);
	}


	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus ReadArrayAsync(uint8 device, AddressType address, DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ReadByteArrayAsync(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	// A C array needs its count: ReadArrayAsync(device, address, std::span(buffer)) starts the whole array, and ReadArrayAsync(device,
	// address, buffer, 1) one element. The call is refused at compile time.
	template <typename Array, AddressWidthIsSpelledOut AddressType>
	requires std::is_array_v<std::remove_reference_t<Array>>
	inline ResultStatus ReadArrayAsync(uint8 device, AddressType address, Array&&) {
		static_assert(std::is_same_v<Array, void>, "I2cAdapter::ReadArrayAsync: a C array needs its count. Write ReadArrayAsync(device, address, std::span(buffer)) for the whole array, or ReadArrayAsync(device, address, buffer, 1) for one element");
		return ResultStatus::invalidParameter;
	}


	// Starts reading into data. The port writes the received bytes into data after this call returns, so the caller keeps data
	// unchanged and alive until the transfer has ended (the complete or error callback). A temporary cannot bind to the reference,
	// so it is refused at compile time.
	template <typename DataType, AddressWidthIsSpelledOut AddressType>
	inline ResultStatus ReadAsync(uint8 device, AddressType address, DataType &data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ReadByteArrayAsync(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}


protected:
	virtual ResultStatus Initialization() = 0;


	template <typename DataType, typename AddressType>
	ResultStatus WriteValue(uint8 device, AddressType address, DataType data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArray(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}


	template <typename DataType, typename AddressType>
	ResultStatus WriteValueAsync(uint8 device, AddressType address, DataType &data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArrayAsync(device, address, sizeof(AddressType), reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}


	virtual ResultStatus StartSlaveListen() {
		return ResultStatus::notSupported;
	}

	// Contract for a port that listens:
	//   - After StopSlaveListen returns, no slave callback is called.
	//   - A transfer it cuts (open, held or deferred) gets no Stop and no EndTransfer.
	//   - StopSlaveListen on a port that is not listening touches nothing and returns ok.
	//   - The one exception: a port with a late read end (ESP32) reports a read end that is already pending inside StopSlaveListen,
	//     before it returns.
	virtual ResultStatus StopSlaveListen() {
		return ResultStatus::notSupported;
	}


	// Waits until readState gives ready or error, for at most the timeout. A port whose transfer ends in a task and not in an interrupt gives a
	// readState that locks, since the task may run on another core, where a volatile does not order the received bytes before the state.
	template <typename ReadState>
	ResultStatus AwaitState(ReadState readState) {
		ResultStatus ended = ResultStatus::busy;
		bool done = WaitFor(
			[&ended, &readState]() -> bool {
				ended = readState();
				return ended == ResultStatus::ready || ended == ResultStatus::error;
			},
			timeout
		);

		if (!done) {
			return ResultStatus::timeout;
		}

		return ended == ResultStatus::ready ? ResultStatus::ok : ResultStatus::error;
	}


	virtual inline void CallSlaveRead(uint8 data) {
		if(onSlaveRead != nullptr) {
			onSlaveRead(data);
		}
	}

	virtual inline uint8 CallSlaveWrite() {
		if(onSlaveWrite != nullptr) {
			return onSlaveWrite();
		}
		return 0;
	}

	virtual inline void CallSlaveEndTransfer() {
		if(onSlaveEndTransfer != nullptr) {
			onSlaveEndTransfer();
		}
	}



	virtual inline void CallSlaveAddressMatch(bool isRead) {
		if(onSlaveAddressMatch != nullptr) {
			onSlaveAddressMatch(isRead);
		}
	}



	virtual inline void CallSlaveStop(bool wasRead) {
		if(onSlaveStop != nullptr) {
			onSlaveStop(wasRead);
		}
	}



	// Contract: onError ends the current transfer, and no Stop or EndTransfer follows for it.
	virtual inline void CallError(Error errorType) {
		if(onError != nullptr) {
			onError(errorType);
		}
	}
};















