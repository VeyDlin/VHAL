#pragma once
#include "IAdapter.h"
#include <Utilities/Callback/Function.h>

#define VHAL_DAC_PAIR_ADAPTER


// Abstract adapter for the two channels of one DAC instance, used as one unit: a value for each channel is written together, and one
// DMA carries the words of both. A port implements the channels, the trigger and the DMA. Parameters holds the output settings of each
// channel and one trigger source, which both channels take.
// SetParameters() initializes the pair and enables both outputs, and only when the initialization succeeded. Pack() builds the word that
// Write() and WriteContinuous() use: the first value in bits 11:0 and the second in bits 27:16, each value cut to 12 bits.
template<typename HandleType, typename DmaHandleType = void*>
class DacPairAdapter: public IAdapter {
public:
	enum class OutputBuffer { Enable, Disable };
	enum class OutputConnection { External, Internal };
	enum class OutputMode { Normal, SampleHold };

	enum class Error { None, DmaUnderrun };

	struct TriggerSourceOption : IOption<uint32> {
		using IOption::IOption;
	};

	struct Channel {
		OutputBuffer outputBuffer = OutputBuffer::Enable;
		OutputConnection outputConnection = OutputConnection::External;
		OutputMode outputMode = OutputMode::Normal;
	};

	struct Parameters {
		Channel first = {};
		Channel second = {};
		TriggerSourceOption triggerSource = {};
	};


public:
	Callback::Function<void(Error error)> onError;


protected:
	HandleType *dacHandle = nullptr;
	Parameters parameters;
	DmaHandleType *dma = nullptr;


public:
	DacPairAdapter() = default;
	explicit DacPairAdapter(HandleType *dac): dacHandle(dac) { }


	// The word of the dual holding register: the first value in bits 11:0 and the second in bits 27:16. Each value is cut to 12 bits.
	static constexpr uint32 Pack(uint16 first, uint16 second) {
		return (static_cast<uint32>(second & 0xFFFU) << 16) | static_cast<uint32>(first & 0xFFFU);
	}


	// Replaces onError while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnError(Callback::Function<void(Error error)> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}


	// Initializes the pair with val. Both outputs are enabled only when the initialization returned ok. The outputs must be disabled
	// before the call: a port returns busy and changes nothing while either output is enabled. A refused call returns its status and
	// leaves the outputs and the stored parameters as they were.
	virtual ResultStatus SetParameters(Parameters val) {
		Parameters previous = parameters;
		parameters = val;
		ResultStatus status = Initialization();
		if (status != ResultStatus::ok) {
			parameters = previous;
			return status;
		}

		peripheryState = PeripheryState::initialized;
		return Enable();
	}


	void SetDma(DmaHandleType *dmaAdapter) {
		dma = dmaAdapter;
	}


	// Writes both values with one write of the dual holding register.
	virtual ResultStatus Write(uint16 first, uint16 second) = 0;

	// Starts the DMA over the words. count is in words, not in bytes.
	virtual ResultStatus WriteContinuous(uint32 *words, uint32 count) = 0;

	virtual ResultStatus StopDma() = 0;

	virtual ResultStatus Enable() = 0;
	virtual ResultStatus Disable() = 0;

	// The address that the DMA writes to: the dual holding register that takes both values.
	virtual uint32 GetDataRegisterAddress() = 0;

	virtual void IrqHandler() = 0;


protected:
	virtual inline void CallError(Error error) {
		if (onError != nullptr) {
			onError(error);
		}
	}
};
