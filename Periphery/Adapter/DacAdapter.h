#pragma once
#include "IAdapter.h"
#include <Utilities/Callback/Function.h>

#define VHAL_DAC_ADAPTER


template<typename HandleType, typename DmaHandleType = void*>
class DacAdapter: public IAdapter {
public:
	enum class OutputBuffer { Enable, Disable };
	enum class OutputConnection { External, Internal };
	enum class OutputMode { Normal, SampleHold };

	enum class Error { None, DmaUnderrun };

	struct TriggerSourceOption : IOption<uint32> {
		using IOption::IOption;
	};

	struct Parameters {
		OutputBuffer outputBuffer = OutputBuffer::Enable;
		OutputConnection outputConnection = OutputConnection::External;
		OutputMode outputMode = OutputMode::Normal;
		TriggerSourceOption triggerSource = {};
	};


protected:
	HandleType *dacHandle;
	Parameters parameters;
	uint8 dacChannel = 1;
	DmaHandleType *dma = nullptr;



public:
	Callback::Function<void(Error errorType)> onError;


public:
	DacAdapter() = default;
	DacAdapter(HandleType *dac, uint8 channel):dacHandle(dac), dacChannel(channel) { }


	// Replaces onError while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnError(Callback::Function<void(Error errorType)> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}


	virtual inline void IrqHandler() = 0;


	virtual ResultStatus Write(uint16 val) = 0;


	virtual void SetParameters(Parameters val) {
		parameters = val;
		if(Initialization() == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		Enable();
	}


	virtual ResultStatus Enable() = 0;
	virtual ResultStatus Disable() = 0;


	virtual void SetDma(DmaHandleType *dmaAdapter) {
		dma = dmaAdapter;
	}


	virtual void EnableDmaRequest() = 0;
	virtual void DisableDmaRequest() = 0;
	virtual void EnableTrigger() = 0;
	virtual void DisableTrigger() = 0;


	virtual ResultStatus WriteContinuous(uint16 *buffer, uint32 count) = 0;
	virtual ResultStatus StopDma() = 0;

	// Data holding register address for external DMA sources (e.g. timer-triggered DMA)
	virtual uint32 GetDataRegisterAddress() = 0;

protected:
	virtual ResultStatus Initialization() = 0;

	virtual inline void CallError(Error error) {
		if (onError != nullptr) {
			onError(error);
		}
	}
};
