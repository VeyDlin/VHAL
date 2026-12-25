#pragma once
#include "IAdapter.h"
#include "GpioAdapter.h"
#include <Utilities/Callback/Function.h>
#include <chrono>
#include <span>
#include <type_traits>

#define VHAL_SPI_ADAPTER


template<typename HandleType>
class SpiAdapter: public IAdapter {
public:

	enum class Mode { Master, Slave };
	enum class Direction { Tx, Rx, TxRx };
	enum class ClockPolarity { Low, High };
	enum class ClockPhase { Edge1, Edge2 };
	enum class FirstBit { Msb, Lsb };
	enum class ChipSelect { Low, High };

	enum class Irq { Tx, Rx, TxRx };

	enum class Error { None, Overrun, ModeFault, FrameFormat };


	// The ports' 16-bit transfer counter and the 16-bit DMA counter (DMA_SxNDT_Msk, DMA_CNDTR_NDT_Msk) hold at most this
	// many bytes, not items: a call compares its item count times sizeof(DataType) with it. The asynchronous calls refuse
	// a longer transfer with outOfRange before anything starts. The caller splits it into several calls.
	static constexpr uint32 maxCountedTransferSize = 0xFFFFU;


	struct Parameters {
		Mode mode = Mode::Master;
		Direction direction = Direction::TxRx;
		ClockPolarity clockPolarity = ClockPolarity::Low;
		ClockPhase clockPhase = ClockPhase::Edge1;
		FirstBit firstBit = FirstBit::Msb;
		uint32 maxSpeedHz = 100;
		GpioAdapter<> *chipSelectPin = nullptr;
		ChipSelect chipSelect = ChipSelect::Low;
	};





protected:
	HandleType *spiHandle;


	uint32 inputBusClockHz = 0;
	uint32 baudRatePrescaler;


	uint32 timeout = 1000;
	bool enableContinuous = false;
	bool isTwoLineInterrupt = false;


	Parameters parameters;
	uint32 clockHz = 0;             // The clock the last successful SetParameters installed. Zero until one has succeeded.

	bool continuousAsyncRxMode = false;
	ResultStatus rxState = ResultStatus::ready;
	uint16 rxDataNeed = 0;
	uint16 rxDataCounter = 0;
	uint8 *rxDataPointer = nullptr;
	uint8 lastRxData = 0;

	bool continuousAsyncTxMode = false;
	ResultStatus txState = ResultStatus::ready;
	uint16 txDataNeed = 0;
	uint16 txDataCounter = 0;
	uint8 *txDataPointer = nullptr;


public:
	Callback::Function<void(Irq irqType)> onInterrupt;
	Callback::Function<void(Error errorType)> onError;



public:
	SpiAdapter() = default;
	SpiAdapter(HandleType *spi, uint32 busClockHz = 0): spiHandle(spi), inputBusClockHz(busClockHz) { }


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

		ResultStatus sizeStatus = CheckSynchronousSize(static_cast<uint64>(buffer.size()));
		if(sizeStatus != ResultStatus::ok) {
			return sizeStatus;
		}

		ChipSelect(true);
		auto status = WriteByteArray(const_cast<uint8*>(buffer.data()), static_cast<uint32>(buffer.size()));
		ChipSelect(false);
		return status;
	}





	template <typename DataType>
	inline ResultStatus WriteArray(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ResultStatus sizeStatus = CheckSynchronousSize(static_cast<uint64>(sizeof(DataType)) * size);
		if(sizeStatus != ResultStatus::ok) {
			return sizeStatus;
		}

		ChipSelect(true);
		auto status = WriteByteArray(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
		ChipSelect(false);
		return status;
	}





	template <typename DataType>
	inline ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteArray<DataType>(const_cast<DataType*>(buffer), size);
	}





	// A read clocks the bus with MOSI held high: every byte received is accompanied by 0xFF on MOSI, because a master
	// receives only while it clocks. A device that watches MOSI while it answers needs that level.
	template <typename DataType>
	inline Result<DataType> Read() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		DataType data;
		ChipSelect(true);
		auto status = ReadByteArray(reinterpret_cast<uint8*>(&data), sizeof(DataType));
		ChipSelect(false);
		return Result<DataType>::Capture(status, data);
	}





	// A read clocks 0xFF on MOSI for every received byte, as Read does.
	// Receives buffer.size() bytes, with the clock of a read as ReadArray(DataType*) does. A buffer longer than 32 bits is refused.
	ResultStatus ReadArray(std::span<uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(buffer.size()) > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		ResultStatus sizeStatus = CheckSynchronousSize(static_cast<uint64>(buffer.size()));
		if(sizeStatus != ResultStatus::ok) {
			return sizeStatus;
		}

		ChipSelect(true);
		auto status = ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		ChipSelect(false);
		return status;
	}


	// A C array needs its count, so that the number of bytes is written: ReadArray(std::span(buffer)) reads the whole array, and
	// ReadArray(buffer, 1) reads one element. The call is refused at compile time.
	template <typename Array>
	requires std::is_array_v<std::remove_reference_t<Array>>
	ResultStatus ReadArray(Array&&) {
		static_assert(std::is_same_v<Array, void>, "SpiAdapter::ReadArray: a C array needs its count. Write ReadArray(std::span(buffer)) for the whole array, or ReadArray(buffer, 1) for one element");
		return ResultStatus::invalidParameter;
	}


	template <typename DataType>
	inline ResultStatus ReadArray(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ResultStatus sizeStatus = CheckSynchronousSize(static_cast<uint64>(sizeof(DataType)) * size);
		if(sizeStatus != ResultStatus::ok) {
			return sizeStatus;
		}

		ChipSelect(true);
		auto status = ReadByteArray(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
		ChipSelect(false);
		return status;
	}





	template <typename DataType>
	inline Result<DataType> WriteRead(DataType data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		DataType outData;
		ChipSelect(true);
		auto status = WriteReadByteArray(reinterpret_cast<uint8*>(&data), reinterpret_cast<uint8*>(&outData), sizeof(DataType));
		ChipSelect(false);
		return Result<DataType>::Capture(status, outData);
	}





	template <typename DataType>
	inline ResultStatus WriteReadArray(DataType *txBuffer, DataType *rxBuffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ResultStatus sizeStatus = CheckSynchronousSize(static_cast<uint64>(sizeof(DataType)) * size);
		if(sizeStatus != ResultStatus::ok) {
			return sizeStatus;
		}

		ChipSelect(true);
		auto status = WriteReadByteArray(reinterpret_cast<uint8*>(txBuffer), reinterpret_cast<uint8*>(rxBuffer), sizeof(DataType) * size);
		ChipSelect(false);
		return status;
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


	// Starts sending the bytes of buffer. A buffer longer than the port counts is refused with outOfRange and nothing is sent.
	ResultStatus WriteArrayAsync(std::span<const uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(buffer.size() > maxCountedTransferSize) {
			return ResultStatus::outOfRange;
		}

		ChipSelect(true);
		return WriteByteArrayAsync(const_cast<uint8*>(buffer.data()), static_cast<uint32>(buffer.size()));
	}





	template <typename DataType>
	inline ResultStatus WriteArrayAsync(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(size > maxCountedTransferSize / sizeof(DataType)) {
			return ResultStatus::outOfRange;
		}

		ChipSelect(true);
		return WriteByteArrayAsync(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}





	template <typename DataType>
	inline ResultStatus WriteArrayAsync(const DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return WriteArrayAsync<DataType>(const_cast<DataType*>(buffer), size);
	}





	template <typename DataType>
	inline ResultStatus ReadAsync(DataType* buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ChipSelect(true);
		return ReadByteArrayAsync(reinterpret_cast<uint8*>(buffer), sizeof(DataType));
	}





	// Starts receiving buffer.size() bytes. A buffer longer than the port counts is refused with outOfRange and nothing is received.
	ResultStatus ReadArrayAsync(std::span<uint8> buffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(buffer.size() > maxCountedTransferSize) {
			return ResultStatus::outOfRange;
		}

		ChipSelect(true);
		return ReadByteArrayAsync(buffer.data(), static_cast<uint32>(buffer.size()));
	}


	// A C array needs its count: ReadArrayAsync(std::span(buffer)) starts the whole array, and ReadArrayAsync(buffer, 1) one element.
	template <typename Array>
	requires std::is_array_v<std::remove_reference_t<Array>>
	inline ResultStatus ReadArrayAsync(Array&&) {
		static_assert(std::is_same_v<Array, void>, "SpiAdapter::ReadArrayAsync: a C array needs its count. Write ReadArrayAsync(std::span(buffer)) for the whole array, or ReadArrayAsync(buffer, 1) for one element");
		return ResultStatus::invalidParameter;
	}


	template <typename DataType>
	inline ResultStatus ReadArrayAsync(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(size > maxCountedTransferSize / sizeof(DataType)) {
			return ResultStatus::outOfRange;
		}

		ChipSelect(true);
		return ReadByteArrayAsync(reinterpret_cast<uint8*>(buffer), sizeof(DataType) * size);
	}





	template <typename DataType>
	inline ResultStatus WriteReadAsync(DataType *txBuffer, DataType *rxBuffer) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ChipSelect(true);
		return WriteReadByteArrayAsync(reinterpret_cast<uint8*>(txBuffer), reinterpret_cast<uint8*>(rxBuffer), sizeof(DataType));
	}





	template <typename DataType>
	inline ResultStatus WriteReadArrayAsync(DataType *txBuffer, DataType *rxBuffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(size > maxCountedTransferSize / sizeof(DataType)) {
			return ResultStatus::outOfRange;
		}

		ChipSelect(true);
		return WriteReadByteArrayAsync(reinterpret_cast<uint8*>(txBuffer), reinterpret_cast<uint8*>(rxBuffer), sizeof(DataType) * size);
	}





	// ---------------






	// Starts writing a buffer without waiting for the bus. Chip select is asserted before the first byte and released
	// after the last one, and the port may split the buffer into several transfers with chip select held across them.
	// Returns busy while an earlier BeginWriteBytes has not been waited for, and outOfRange when the buffer needs more
	// transfers than the port can queue. The caller must keep the buffer unchanged until WaitWriteBytes reports ok.
	// Ports without this capability return notSupported, and the caller falls back to the synchronous write.
	virtual ResultStatus BeginWriteBytes(const uint8 *, uint32) {
			if(peripheryState == PeripheryState::deinitialized) {
				return ResultStatus::noInit;
			}

		return ResultStatus::notSupported;
	}


	// Waits up to timeoutMs for the write started by BeginWriteBytes. Returns ok when no write is in flight (also when
	// none was started), timeout when it is still running. A timeout of 0 only polls. Ports without asynchronous writes
	// return notSupported.
	virtual ResultStatus WaitWriteBytes(uint32) {
			if(peripheryState == PeripheryState::deinitialized) {
				return ResultStatus::noInit;
			}

		return ResultStatus::notSupported;
	}


	// Checks that a buffer can be used for transfers on this port (for example, that a DMA engine can read it). Returns
	// ok when it can, and invalidParameter when it cannot. Ports without such a restriction accept every buffer.
	virtual ResultStatus CheckDmaBuffer(const uint8 *, uint32) {
			if(peripheryState == PeripheryState::deinitialized) {
				return ResultStatus::noInit;
			}

		return ResultStatus::ok;
	}


	// Holds one chip-select window across the transfers between the two calls. Every WriteArray, ReadArray and
	// WriteReadArray from Continuous(true) to Continuous(false) reaches the device as one window, whether the port drives
	// chip select through Parameters::chipSelectPin or through the SPI peripheral. A port that cannot hold the window must
	// refuse the transfer. BeginWriteBytes and the asynchronous calls do not join the window: a port that supports them
	// returns busy while the window is open.
	virtual void Continuous(bool enable) {
		if(enable) {
			ChipSelect(true);
			enableContinuous = true;
		} else {
			enableContinuous = false;
			ChipSelect(false);
		}
	}




	virtual void ChipSelect(bool isSelect) {
		if(parameters.chipSelectPin == nullptr || enableContinuous || parameters.mode == Mode::Slave) {
			return;
		}

		parameters.chipSelectPin->SetState(isSelect);
	}







public:
	virtual Result<uint32> SetParameters(Parameters val) {
		parameters = val;

		auto prescaler = CalculatePrescaler();

		auto initStatus = Initialization();
		if(initStatus != ResultStatus::ok) {
			return initStatus;
		}

		peripheryState = PeripheryState::initialized;

		clockHz = prescaler;

		if(parameters.chipSelectPin == nullptr) {
			return Ok<uint32>(prescaler);
		}

		auto mode = parameters.mode == Mode::Slave ?
				GpioAdapter<>::Mode::InterruptFalling :
				GpioAdapter<>::Mode::Output;

		auto gpioStatus = parameters.chipSelectPin->SetParameters({
			.mode = mode,
			.pull = GpioAdapter<>::Pull::None,
			.speed = GpioAdapter<>::Speed::Medium
		});
		parameters.chipSelectPin->SetInversion(parameters.chipSelect == ChipSelect::Low);


		ChipSelect(false);

		return Result<uint32>::Capture(gpioStatus, prescaler);
	}


	// The clock the port runs at, in hertz. Zero when it is not known.
	uint32 ClockHz() const {
		return clockHz;
	}


	// Sets the fastest clock the port reaches at or below maxSpeedHz, with the other parameters unchanged, and returns the clock it
	// set. The port may set a clock above maxSpeedHz when it reaches no lower one; the caller compares the two.
	virtual Result<uint32> SetClock(uint32 maxSpeedHz) {
			if(peripheryState == PeripheryState::deinitialized) {
				return ResultStatus::noInit;
			}

		Parameters next = parameters;
		next.maxSpeedHz = maxSpeedHz;
		return SetParameters(next);
	}


	virtual void SetTimeout(uint32 val) {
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


	virtual ResultStatus SetContinuousAsyncTxMode(bool mode) {
			if(peripheryState == PeripheryState::deinitialized) {
				return ResultStatus::noInit;
			}

		auto status = mode ? StartContinuousAsyncTxMode() : StopContinuousAsyncTxMode();
		if(status == ResultStatus::ok) {
			continuousAsyncTxMode = mode;
		}
		return status;
	}


	virtual ResultStatus SetContinuousAsyncRxMode(bool mode) {
			if(peripheryState == PeripheryState::deinitialized) {
				return ResultStatus::noInit;
			}

		auto status = mode ? StartContinuousAsyncRxMode() : StopContinuousAsyncRxMode();
		if(status == ResultStatus::ok) {
			continuousAsyncRxMode = mode;
		}
		return status;
	}


	virtual uint16 GetLastRxData() {
		return lastRxData;
	}


	virtual void IrqHandler() = 0;


	virtual void AbortReceive() = 0;
	virtual void AbortTransmit() = 0;


	virtual void AbortAll() {
		AbortTransmit();
		AbortReceive();
	}





protected:
	virtual ResultStatus Initialization() = 0;
	virtual uint32 CalculatePrescaler() = 0;

	virtual ResultStatus WriteByteArray(uint8 *buffer, uint32 size) = 0;
	virtual ResultStatus ReadByteArray(uint8 *buffer, uint32 size) = 0;
	virtual ResultStatus WriteReadByteArray(uint8 *txBuffer, uint8 *rxBuffer, uint32 size) = 0;

	virtual ResultStatus WriteByteArrayAsync(uint8 *buffer, uint32 size) = 0;
	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint32 size) = 0;
	virtual ResultStatus WriteReadByteArrayAsync(uint8 *txBuffer, uint8 *rxBuffer, uint32 size) = 0;


	virtual ResultStatus StartContinuousAsyncRxMode() {
		return ResultStatus::notSupported;
	}

	virtual ResultStatus StopContinuousAsyncRxMode() {
		return ResultStatus::notSupported;
	}

	virtual ResultStatus StartContinuousAsyncTxMode() {
		return ResultStatus::notSupported;
	}

	virtual ResultStatus StopContinuousAsyncTxMode() {
		return ResultStatus::notSupported;
	}


	template <typename DataType>
	ResultStatus WriteValue(DataType data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ChipSelect(true);
		auto status = WriteByteArray(reinterpret_cast<uint8*>(&data), sizeof(DataType));
		ChipSelect(false);
		return status;
	}


	template <typename DataType>
	ResultStatus WriteValueAsync(DataType &data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ChipSelect(true);
		return WriteByteArrayAsync(reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}


	// Checks a synchronous transfer, given in bytes, before its chip select is asserted. Returns outOfRange when the port cannot count that many
	// bytes. The default accepts every size, as the ESP32 chunks its synchronous transfers.
	virtual ResultStatus CheckSynchronousSize(uint64) {
		return ResultStatus::ok;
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















