#pragma once
#include "IAdapter.h"
#include <span>

#define VHAL_ADC_ADAPTER


template<typename HandleType, typename DMAHandleType = void*>
class ADCAdapter: public IAdapter {
public:
    struct TriggerSourceOption : IOption<uint32> {
    	using IOption::IOption;
    };

    struct CommonSamplingOption : IOption<uint32> {
    	using IOption::IOption;
    };

	enum class Irq { Conversion, Injected, Watchdog, Sampling, ConfigReady };

	enum class Error { None, Overrun, ModeFault, FrameFormat, AdcConfig };

	enum class Resolution : uint8 { B6 = 6, B8 = 8, B10 = 10, B12 = 12, B14 = 14, B16 = 16 };
	enum class DataAlignment { Left, Right };
	enum class ScanMode { Enable, Disable };
	enum class ContinuousMode { Single, Continuous };

	struct Parameters {
		ScanMode scanMode = ScanMode::Enable;
		Resolution resolution = Resolution::B12;
		DataAlignment dataAlignment = DataAlignment::Right;
	};


	struct RegularParameters {
		TriggerSourceOption triggerSource;
		ContinuousMode continuousMode = ContinuousMode::Single;
	};


	struct InjectedParameters {
		TriggerSourceOption triggerSource;
		ContinuousMode continuousMode = ContinuousMode::Single;
	};


	struct RegularChannel {
		uint8 channel;
		uint32 maxSamplingTimeNs;
	};


	struct RegularChannelCommonSampling {
		uint8 channel;
		CommonSamplingOption commonSampling;
	};


	struct InjecteChannel {
		uint8 channel;
		uint32 maxSamplingTimeNs;
	};


	// Analog watchdog. number selects the watchdog (1 to 3, or 1 on a port with one). allChannels guards every channel;
	// otherwise channel is the one guarded. low and high are the thresholds, which must be exact on the watchdog.
	struct WatchdogParameters {
		uint8 number = 1;
		bool allChannels = false;
		uint8 channel = 0;
		uint16 low = 0;
		uint16 high = 0xFFFF;
	};



protected:
	HandleType *adcHandle = nullptr;
	Parameters parameters;
	RegularParameters regularParameters;
	InjectedParameters injectedParameters;

	uint32 timeout = 1000;

	ResultStatus state = ResultStatus::ready;
	uint16 dataNeed = 0;
	uint16 dataCounter = 0;
	uint8 *dataPointer = nullptr;
	uint8 *dataPointerOriginal = nullptr;
	volatile uint16 lastData = 0;
	DMAHandleType *dma = nullptr;



public:
	std::function<void(Irq irqType, uint8 channel)> onInterrupt;
	std::function<void(Error errorType)> onError;



public:
	ADCAdapter() = default;
	ADCAdapter(HandleType *adc):adcHandle(adc) { }
	virtual ~ADCAdapter() = default;


	// Replaces onInterrupt while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnInterrupt(std::function<void(Irq irqType, uint8 channel)> handler) {
		std::function<void(Irq irqType, uint8 channel)> old;
		System::CriticalSection(true);
		old = std::move(onInterrupt);
		onInterrupt = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onError while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnError(std::function<void(Error errorType)> handler) {
		std::function<void(Error errorType)> old;
		System::CriticalSection(true);
		old = std::move(onError);
		onError = std::move(handler);
		System::CriticalSection(false);
	}



	template <typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size = 1) {
		return ReadByteArray(reinterpret_cast<uint8*>(buffer), static_cast<uint16>(sizeof(DataType) * size));
	}


	template <typename DataType>
	inline Result<DataType> Read() {
		DataType data;
		return Result<DataType>::Capture(
			ReadByteArray(reinterpret_cast<uint8*>(&data), sizeof(DataType)), data
		);
	}





	// ---------------





	template <typename DataType>
	inline ResultStatus ReadArrayAsync(DataType* buffer, uint32 size = 1) {
		return ReadByteArrayAsync(reinterpret_cast<uint8*>(buffer), static_cast<uint16>(sizeof(DataType) * size));
	}


	template <typename DataType>
	inline ResultStatus ReadAsync(DataType &data) {
		return ReadByteArrayAsync(reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}





public:
	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		return Initialization();
	}



	virtual ResultStatus ConfigRegularGroup(RegularParameters val, const std::initializer_list<RegularChannel>& regularGroup) {
		regularParameters = val;
		auto regular = RegularInitialization(static_cast<uint8>(regularGroup.size()));
		if(regular != ResultStatus::ok) {
			return regular;
		}

		uint8 rank = 1;
		for(auto &channel : regularGroup) {
			auto status = SetRegularChannel(channel, rank++);
			if(status.IsErr()) {
				return status.Error();
			}
		}

	    return ResultStatus::ok;
	}





	virtual ResultStatus ConfigInjectedGroup(const std::initializer_list<InjecteChannel>& injectedGroup) {
		uint8 rank = 1;
		for(auto &channel : injectedGroup) {
			auto status = SetInjectedChannel(channel, rank++);
			if(status.IsErr()) {
				return status.Error();
			}
		}

	    return InjectedInitialization(rank - 1);
	}


	virtual ResultStatus ConfigInjectedGroup(InjectedParameters val, const std::initializer_list<InjecteChannel>& injectedGroup) {
		injectedParameters = val;
		return ConfigInjectedGroup(injectedGroup);
	}


	// Starts the injected group. A software trigger starts a conversion now. An external trigger is armed, and the
	// conversion starts on its event. The end-of-sequence interrupt is enabled and calls onInterrupt(Irq::Injected, 0).
	virtual ResultStatus StartInjected() {
		return ResultStatus::notSupported;
	}


	// Reads the result of injected rank 1 to 4. The rank is the position of the channel in the injected group.
	virtual Result<uint16> ReadInjected(uint8) {
		return { ResultStatus::notSupported };
	}


	// Starts the injected group, waits for its end within the timeout, then copies the result of each rank into out.
	// out must hold at least as many results as the group has channels.
	virtual ResultStatus ReadInjectedGroup(std::span<uint16>) {
		return ResultStatus::notSupported;
	}


	// Sets the thresholds and the channels of one analog watchdog, clears its flag, and enables it and its interrupt. The
	// interrupt calls onInterrupt(Irq::Watchdog, number).
	virtual ResultStatus SetWatchdog(const WatchdogParameters &) {
		return ResultStatus::notSupported;
	}


	// Disables one analog watchdog and its interrupt.
	virtual ResultStatus DisableWatchdog(uint8) {
		return ResultStatus::notSupported;
	}


	// Enables or disables the end-of-sampling interrupt. The interrupt calls onInterrupt(Irq::Sampling, 0).
	virtual ResultStatus SetSamplingEvent(bool) {
		return ResultStatus::notSupported;
	}




	// TODO: [VHAL] [ADC] [ADAPTER] [ADD SUPPORT] ConfigCommonSampling()
	// TODO: virtual ResultStatus ConfigCommonSampling(CCommonSampling commonSampling, uint32 maxSamplingTimeNs) = 0;





	void SetTimeout(uint32 val) {
		timeout = val;
	}



	virtual ResultStatus Calibration() = 0;



	virtual inline void IrqHandler() = 0;





	virtual void AbortRegular() = 0;
	virtual void AbortInjected() = 0;
	virtual void AbortWatchDog() = 0;
	virtual void AbortSampling() = 0;
	virtual void AbortConfigurationReady() = 0;

	virtual void AbortAll() {
		AbortRegular();
		AbortInjected();
		AbortWatchDog();
		AbortSampling();
		AbortConfigurationReady();
	}


	virtual void SetDMA(DMAHandleType *dmaAdapter) {
		dma = dmaAdapter;
	}



protected:
	virtual ResultStatus Initialization() = 0;
	virtual ResultStatus RegularInitialization(uint8 rankLength) = 0;
	virtual ResultStatus InjectedInitialization(uint8 rankLength) = 0;


	virtual ResultStatus ReadByteArray(uint8 *buffer, uint16 size) = 0;
	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) = 0;

	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) = 0;
	virtual Result<uint32> SetInjectedChannel(const InjecteChannel &channel, uint8 rank) = 0;




	virtual inline void CallInterrupt(Irq irqType, uint8 channel = 0) {
		if(onInterrupt != nullptr) {
			onInterrupt(irqType, channel);
		}
	}


	virtual inline void CallError(Error error) {
		if(onError != nullptr) {
			onError(error);
		}
	}


	// The low bits of an analog watchdog threshold that must be zero at this resolution. The comparison is on the left-aligned
	// 12-bit data, so a lower resolution leaves the low 12 - n bits of the data at zero (RM0444 Table 77).
	virtual inline uint16 WatchdogLowBitsMask() {
		switch (parameters.resolution) {
			case Resolution::B6: return 0x3F;
			case Resolution::B8: return 0x0F;
			case Resolution::B10: return 0x03;
			default: return 0;
		}
	}


	virtual inline uint8 GetResolutionByte() {
		return static_cast<uint8>(parameters.resolution) > 8 ? 2 : 1;
	}


};
