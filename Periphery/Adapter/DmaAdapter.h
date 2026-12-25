#pragma once
#include "IAdapter.h"
#include <Utilities/Callback/Function.h>
#include <span>

#define VHAL_DMA_ADAPTER


template<typename HandleType>
class DmaAdapter : public IAdapter {
public:
	struct DmaPeripheralOption : IOption<uint32> {
		using IOption::IOption;
	};

	enum class DataWidth : uint8 { B8 = 8, B16 = 16, B32 = 32 };

	enum class Direction {
		MemoryToPeripheral,
		PeripheralToMemory,
		MemoryToMemory
	};

	enum class AddressMode {
		FixedToIncrementing,    	// peripheral -> memory (RX)
		IncrementingToFixed,    	// memory -> peripheral (TX)
		IncrementingToIncrementing 	// memory -> memory
	};

	struct Parameters {
		DmaPeripheralOption peripheral;
		Direction direction = Direction::MemoryToPeripheral;
		AddressMode addressMode = AddressMode::IncrementingToFixed;
		bool circularMode = false;
		bool enableTransferCompleteIT = true;
		DataWidth dataWidth = DataWidth::B8;
		DataWidth periphDataWidth = static_cast<DataWidth>(0);
		uint32 priority = 0;
	};


protected:
	HandleType *dmaHandle;
	uint32 dmaChannel;
	Parameters parameters;

	// The run mode of the transfer that was started last. The interrupt and the status read this copy, so a SetParameters
	// during a run cannot change how the run ends.
	volatile bool runCircular = false;

	uint32 lastTransferSize = 0;

public:
	Callback::Function<void()> onTransferComplete;
	Callback::Function<void()> onHalfTransfer;
	Callback::Function<void()> onError;

public:
	DmaAdapter()
		: dmaHandle(nullptr), dmaChannel(0) { }

	DmaAdapter(HandleType *dma, uint32 channel)
		: dmaHandle(dma), dmaChannel(channel) { }


	// Replaces onTransferComplete while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnTransferComplete(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onTransferComplete = handler;
		System::CriticalSection(false);
	}


	// Replaces onHalfTransfer while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnHalfTransfer(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onHalfTransfer = handler;
		System::CriticalSection(false);
	}


	// Replaces onError while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnError(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}


	ResultStatus SetParameters(const Parameters &params) {
		parameters = params;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}

	virtual void IrqHandler() = 0;

	virtual ResultStatus GetStatus() = 0;

	virtual uint32 GetLastTransferSize() const {
		return lastTransferSize;
	}


	const Parameters &GetParameters() const {
		return parameters;
	}


	// The width of the peripheral side. Zero in periphDataWidth means the same width as the memory side.
	constexpr DataWidth GetPeriphDataWidth() const {
		return (parameters.periphDataWidth != static_cast<DataWidth>(0))
			? parameters.periphDataWidth
			: parameters.dataWidth;
	}


	// The transfer counter is defined only when both sides have the same width. A pair that differs is refused by the
	// ports at the start, so a count is the same number of items on the peripheral side and the memory side.
	ResultStatus CheckWidths() const {
		return (GetPeriphDataWidth() == parameters.dataWidth)
			? ResultStatus::ok
			: ResultStatus::invalidParameter;
	}


	// The run mode of the transfer that was started last. A running channel is read through this, not through the parameters.
	bool IsRunCircular() const {
		return runCircular;
	}


	// Checks that the channel is set up for the peripheral request, direction and width the caller expects. Both sides
	// use the same width: the peripheral register and the caller's buffer element.
	ResultStatus CheckPeripheral(uint32 request, Direction direction, DataWidth width) const {
		if (parameters.peripheral.Get() != request) {
			return ResultStatus::invalidParameter;
		}

		if (parameters.direction != direction) {
			return ResultStatus::invalidParameter;
		}

		if (GetPeriphDataWidth() != width || parameters.dataWidth != width) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// Converts a size in bytes into a count of items of itemBytes each. A size of zero, a size that is not a whole number
	// of items and a count above maxCount are refused.
	static ResultStatus ItemCount(uint32 sizeBytes, uint32 itemBytes, uint32 maxCount, uint32 &count) {
		count = 0;

		if (itemBytes == 0 || sizeBytes == 0 || sizeBytes % itemBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		uint32 items = sizeBytes / itemBytes;
		if (items > maxCount) {
			return ResultStatus::invalidParameter;
		}

		count = items;
		return ResultStatus::ok;
	}


	// Status rules shared by the ports. An error latched by the interrupt or seen in the flags wins. A circular transfer
	// never completes: it is ok while the channel runs and stop once it is off. A normal transfer is ok after its
	// completion is latched, busy while the channel runs, and stop when the channel is off before the completion.
	static ResultStatus LatchedStatus(bool errorLatched, bool completeLatched, bool circular, bool channelEnabled) {
		if (errorLatched) {
			return ResultStatus::error;
		}

		if (circular) {
			return channelEnabled ? ResultStatus::ok : ResultStatus::stop;
		}

		if (completeLatched) {
			return ResultStatus::ok;
		}

		return channelEnabled ? ResultStatus::busy : ResultStatus::stop;
	}

	// The count is the number of items of to. The span is not a template argument, so an array converts to it. A transfer longer
	// than 32 bits is refused with outOfRange, and nothing starts.
	template <typename T>
	ResultStatus Start(const T* from, std::type_identity_t<std::span<T>> to) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(static_cast<uint64>(sizeof(T)) * to.size() > maxUint32Value) {
			return ResultStatus::outOfRange;
		}

		return StartTransfer(
			reinterpret_cast<const uint8*>(from),
			reinterpret_cast<uint8*>(to.data()),
			static_cast<uint32>(sizeof(T) * to.size())
		);
	}


	template <typename T>
	ResultStatus Start(const T* from, T* to, uint32 count) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartTransfer(
			reinterpret_cast<const uint8*>(from),
			reinterpret_cast<uint8*>(to),
			sizeof(T) * count
		);
	}

	virtual ResultStatus Stop() = 0;

protected:
	virtual ResultStatus StartTransfer(const uint8* from, uint8* to, uint32 size) = 0;
	virtual ResultStatus Initialization() = 0;

	// Called by a port when a transfer starts, after the channel accepted it.
	void LatchRunMode() {
		runCircular = parameters.circularMode;
	}

	inline void CallTransferComplete() {
		if (onTransferComplete) {
			onTransferComplete();
		}
	}

	inline void CallHalfTransfer() {
		if (onHalfTransfer) {
			onHalfTransfer();
		}
	}

	inline void CallError() {
		if (onError) {
			onError();
		}
	}
};
