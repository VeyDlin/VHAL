#pragma once
#include "IAdapter.h"
#include <Utilities/Callback/Function.h>
#include <chrono>
#include <span>
#include <string_view>
#include <type_traits>

#define VHAL_UART_ADAPTER


template<typename HandleType>
class UartAdapter: public IAdapter {
public:
	enum class DataBits { B7, B8 };
	enum class StopBits { B1, B2 };
	enum class Parity { None, Even, Odd };
	enum class Mode { Tx, Rx, TxRx };
	enum class FlowControl { None, Rts, Cts, RtsCts };
	enum class OverSampling { B8, B16 };

	enum class Irq { Tx, Rx };

	enum class Error { None, Parity, Noise, Frame, Overrun };

	struct Parameters {
		uint32 baudRate = 115200;
		StopBits stopBits = StopBits::B1;
		Parity parity = Parity::None;
		Mode mode = Mode::TxRx;
		FlowControl flowControl = FlowControl::None;
		OverSampling overSampling = OverSampling::B16;
		// The parity bit, when parity is on, is added to these data bits on every port.
		DataBits dataBits = DataBits::B8;
	};


protected:
	HandleType *uartHandle;
	Parameters parameters;

	uint32 timeout = 1000;

	// The two states are written by the interrupt and polled by the owner through GetRxState and GetTxState, so they are volatile: every
	// read reaches memory, and a wait loop sees the interrupt's write.
	bool continuousAsyncRxMode = false;
	volatile ResultStatus rxState = ResultStatus::ready;
	uint32 rxDataNeed = 0;
	uint32 rxDataCounter = 0;
	uint8 *rxDataPointer = nullptr;
	uint8 lastRxData = 0;

	bool continuousAsyncTxMode = false;
	volatile ResultStatus txState = ResultStatus::ready;
	uint32 txDataNeed = 0;
	uint32 txDataCounter = 0;
	uint8 *txDataPointer = nullptr;


public:
	Callback::Function<void(Irq irqType)> onInterrupt;
	Callback::Function<void(Error errorType)> onError;





public:
	UartAdapter() = default;
	UartAdapter(HandleType *uart): uartHandle(uart) { }


	// Replaces onInterrupt while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnInterrupt(Callback::Function<void(Irq irqType)> handler) {
		System::CriticalSection(true);
		onInterrupt = handler;
		System::CriticalSection(false);
	}


	// Replaces onError while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnError(Callback::Function<void(Error errorType)> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}





	// The width of a value is its type: a bare int is refused, see WidthIsSpelledOut.
	template <WidthIsSpelledOut DataType>
	inline ResultStatus Write(DataType data) {
		return WriteValue<DataType>(data);
	}


	// The explicit form, for a value of type int: Write<int32>(value).
	template <typename DataType>
	inline ResultStatus Write(std::type_identity_t<DataType> data) {
		return WriteValue<DataType>(data);
	}


	// Sends the bytes of buffer as they are. A buffer longer than 32 bits is refused with outOfRange and nothing is sent.
	ResultStatus WriteArray(std::span<const uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return WriteByteArray(const_cast<uint8*>(buffer.data()), static_cast<uint32>(buffer.size()));
	}


	template <typename DataType>
	inline ResultStatus WriteArray(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArray(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	template <typename DataType>
	inline ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArray(const_cast<uint8*>(reinterpret_cast<const uint8*>(buffer)), sizeof(DataType) * size);
	}


	// Sends the characters of text, without a terminating zero. A text longer than 32 bits is refused with outOfRange.
	ResultStatus WriteString(std::string_view text) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(text.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return WriteByteArray(const_cast<uint8*>(reinterpret_cast<const uint8*>(text.data())), static_cast<uint32>(text.size()));
	}


	// Receives buffer.size() bytes. A buffer longer than 32 bits is refused with outOfRange and nothing is received.
	ResultStatus ReadArray(std::span<uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
	}


	// Receives one value through a pointer, as ReadArray(buffer, 1) does. Only a pointer binds here: a C array is refused below.
	template <typename Pointer>
	requires std::is_pointer_v<std::remove_cvref_t<Pointer>>
	ResultStatus ReadArray(Pointer&& buffer) {
		return ReadArray(buffer, 1U);
	}


	// Receives size values of DataType through a pointer.
	template <typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ReadByteArray(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	// A C array needs its count, so that the number of bytes is written: ReadArray(std::span(buffer)) reads the whole array, and
	// ReadArray(buffer, 1) reads one element. The call is refused at compile time.
	template <typename Array>
	requires std::is_array_v<std::remove_reference_t<Array>>
	ResultStatus ReadArray(Array&&) {
		static_assert(std::is_same_v<Array, void>, "UartAdapter::ReadArray: a C array needs its count. Write ReadArray(std::span(buffer)) for the whole array, or ReadArray(buffer, 1) for one element");
		return ResultStatus::invalidParameter;
	}


	// Reads one value of DataType. For several values use ReadArray().
	template <typename DataType>
	inline Result<DataType> Read() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		DataType data;
		return Result<DataType>::Capture(
			ReadByteArray(reinterpret_cast<uint8*>(&data), sizeof(DataType)), data
		);
	}





	// ---------------





	// The width of a value is its type: a bare int is refused, see WidthIsSpelledOut.
	template <WidthIsSpelledOut DataType>
	inline ResultStatus WriteAsync(DataType &data) {
		return WriteValueAsync<DataType>(data);
	}


	// The explicit form, for a value of type int: WriteAsync<int32>(value).
	template <typename DataType>
	inline ResultStatus WriteAsync(std::type_identity_t<DataType> &data) {
		return WriteValueAsync<DataType>(data);
	}





	// Starts sending the bytes of buffer. A buffer longer than 32 bits is refused with outOfRange and nothing is sent.
	ResultStatus WriteArrayAsync(std::span<const uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return StartWriteAsync(const_cast<uint8*>(buffer.data()), static_cast<uint32>(buffer.size()));
	}


	template <typename DataType>
	ResultStatus WriteArrayAsync(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartWriteAsync(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}





	template <typename DataType>
	inline ResultStatus WriteArrayAsync(const DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartWriteAsync(const_cast<uint8*>(reinterpret_cast<const uint8*>(buffer)), sizeof(DataType) * size);
	}





	// Starts sending the characters of text, without a terminating zero. A text longer than 32 bits is refused with outOfRange.
	ResultStatus WriteStringAsync(std::string_view text) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(text.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return StartWriteAsync(const_cast<uint8*>(reinterpret_cast<const uint8*>(text.data())), static_cast<uint32>(text.size()));
	}










	// Starts receiving buffer.size() bytes. A buffer longer than 32 bits is refused with outOfRange and nothing is received.
	ResultStatus ReadArrayAsync(std::span<uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return StartReadAsync(buffer.data(), static_cast<uint32>(buffer.size()));
	}


	// Starts receiving one value through a pointer, as ReadArrayAsync(buffer, 1) does. A C array is refused below.
	template <typename Pointer>
	requires std::is_pointer_v<std::remove_cvref_t<Pointer>>
	inline ResultStatus ReadArrayAsync(Pointer&& buffer) {
		return ReadArrayAsync(buffer, 1U);
	}


	template <typename DataType>
	inline ResultStatus ReadArrayAsync(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartReadAsync(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}


	// A C array needs its count: ReadArrayAsync(std::span(buffer)) starts the whole array, and ReadArrayAsync(buffer, 1) one element.
	template <typename Array>
	requires std::is_array_v<std::remove_reference_t<Array>>
	inline ResultStatus ReadArrayAsync(Array&&) {
		static_assert(std::is_same_v<Array, void>, "UartAdapter::ReadArrayAsync: a C array needs its count. Write ReadArrayAsync(std::span(buffer)) for the whole array, or ReadArrayAsync(buffer, 1) for one element");
		return ResultStatus::invalidParameter;
	}





	// Reads one value of DataType into data.
	template <typename DataType>
	inline ResultStatus ReadAsync(DataType &data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartReadAsync(reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}





public:
	// On any status other than ok the previous Parameters are kept, so they match the registers that were left unchanged.
	ResultStatus SetParameters(Parameters val) {
		Parameters previous = parameters;
		parameters = val;
		ResultStatus status = Initialization();
		if(status != ResultStatus::ok) {
			parameters = previous;
		}

		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	const Parameters& GetParameters() const {
		return parameters;
	}


	void SetTimeout(uint32 val) {
		timeout = val;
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


	ResultStatus SetContinuousAsyncTxMode(bool mode) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		auto status = mode ? StartContinuousAsyncTxMode() : StopContinuousAsyncTxMode();
		if(status == ResultStatus::ok) {
			continuousAsyncTxMode = mode;
		}
		return status;
	}


	// The mode is set before the port starts, because the receive interrupt can run as soon as it is enabled, and it reads the
	// mode to choose between the callback and a read buffer. The mode is cleared after the port stops, so an interrupt that runs
	// during the stop still takes the callback path. A start that fails clears the mode again.
	ResultStatus SetContinuousAsyncRxMode(bool mode) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(!mode) {
			ResultStatus stopStatus = StopContinuousAsyncRxMode();
			if(stopStatus == ResultStatus::ok) {
				continuousAsyncRxMode = false;
			}
			return stopStatus;
		}

		if(continuousAsyncRxMode) {
			return ResultStatus::notAvailable;
		}

		if(rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		continuousAsyncRxMode = true;
		ResultStatus startStatus = StartContinuousAsyncRxMode();
		if(startStatus != ResultStatus::ok) {
			continuousAsyncRxMode = false;
		}
		return startStatus;
	}


	uint16 GetLastRxData() {
		return lastRxData;
	}


	virtual void IrqHandler() = 0;


	virtual void AbortReceive() = 0;
	virtual void AbortTransmit() = 0;


	virtual void AbortAll() {
		AbortTransmit();
		AbortReceive();
	}


	virtual inline ResultStatus GetRxState() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return rxState;
	}

	virtual inline ResultStatus GetTxState() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return txState;
	}

	virtual inline uint32 GetRxDataCounter() {
		return rxDataCounter;
	}

	virtual inline uint32 GetTxDataCounter() {
		return txDataCounter;
	}



protected:
	virtual ResultStatus Initialization() = 0;

	virtual ResultStatus WriteByteArray(uint8* buffer, uint32 size) = 0;
	virtual ResultStatus ReadByteArray(uint8* buffer, uint32 size) = 0;
	virtual ResultStatus WriteByteArrayAsync(uint8* buffer, uint32 size) = 0;
	virtual ResultStatus ReadByteArrayAsync(uint8* buffer, uint32 size) = 0;


	// Every asynchronous call returns invalidParameter for a size of 0 and sends or receives nothing. Size 0 is refused
	// here, so no port starts a transfer that has no byte.
	template <typename DataType>
	ResultStatus WriteValue(DataType data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteByteArray(reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}


	template <typename DataType>
	ResultStatus WriteValueAsync(DataType &data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartWriteAsync(reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}


	inline ResultStatus StartWriteAsync(uint8* buffer, uint32 size) {
		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		return WriteByteArrayAsync(buffer, size);
	}


	inline ResultStatus StartReadAsync(uint8* buffer, uint32 size) {
		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		return ReadByteArrayAsync(buffer, size);
	}


	virtual ResultStatus StartContinuousAsyncRxMode() {
		return ResultStatus::notSupported;
	}

	virtual ResultStatus StopContinuousAsyncRxMode() {
		return ResultStatus::notSupported;
	}

	// Continuous TX is not implemented on any port: the default is notSupported.
	virtual ResultStatus StartContinuousAsyncTxMode() {
		return ResultStatus::notSupported;
	}

	virtual ResultStatus StopContinuousAsyncTxMode() {
		return ResultStatus::notSupported;
	}


	virtual inline void CallInterrupt(Irq irqType) {
		if(onInterrupt != nullptr) {
			onInterrupt(irqType);
		}
	 }

	virtual inline void CallError(Error error) {
		if(onError != nullptr) {
			onError(error);
		}
	 }



};















