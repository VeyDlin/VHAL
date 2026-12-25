#pragma once
#include "IAdapter.h"
#include <Utilities/Callback/Function.h>
#include <chrono>
#include <span>
#include <type_traits>

#define VHAL_ADC_ADAPTER


template<typename HandleType, typename DmaHandleType = void*>
class AdcAdapter: public IAdapter {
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
		TriggerSourceOption triggerSource = {};
		ContinuousMode continuousMode = ContinuousMode::Single;
	};


	struct InjectedParameters {
		TriggerSourceOption triggerSource = {};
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
	// otherwise channel is the one guarded. low and high are thresholds in result units at the current resolution, right
	// aligned as Read returns them. FullScale as high means the top of that range, (1 << n) - 1.
	struct WatchdogParameters {
		static constexpr uint16 FullScale = 0xFFFF;

		uint8 number = 1;
		bool allChannels = false;
		uint8 channel = 0;
		uint16 low = 0;
		uint16 high = FullScale;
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
	DmaHandleType *dma = nullptr;

	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes an ADC adapter through its base.
	~AdcAdapter() = default;



public:
	Callback::Function<void(Irq irqType, uint8 channel)> onInterrupt;
	Callback::Function<void(Error errorType)> onError;



public:
	// The ports read with a 16-bit byte count, so one call reads at most this many bytes.
	static constexpr uint32 maxCountedBytes = 0xFFFFU;


public:
	AdcAdapter() = default;
	AdcAdapter(HandleType *adc):adcHandle(adc) { }


	// Replaces onInterrupt while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnInterrupt(Callback::Function<void(Irq irqType, uint8 channel)> handler) {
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



	// Receives one value through a pointer, as ReadArray(buffer, 1) does. A C array is refused below.
	template <typename Pointer>
	requires std::is_pointer_v<std::remove_cvref_t<Pointer>>
	ResultStatus ReadArray(Pointer&& buffer) {
		return ReadArray(buffer, 1U);
	}


	// A read longer than the 16-bit byte count of the ports is refused with outOfRange, and nothing is read.
	template <typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint64 bytes = static_cast<uint64>(sizeof(DataType)) * size;
		if(bytes > maxCountedBytes) {
			return ResultStatus::outOfRange;
		}

		return ReadByteArray(reinterpret_cast<uint8*>(buffer), static_cast<uint16>(bytes));
	}


	// A C array needs its count, so that the number of values is written: ReadArray(buffer, n) reads n values, and ReadArray(buffer, 1)
	// reads one. The call without a count is refused at compile time.
	template <typename Array>
	requires std::is_array_v<std::remove_reference_t<Array>>
	ResultStatus ReadArray(Array&&) {
		static_assert(std::is_same_v<Array, void>, "AdcAdapter::ReadArray: a C array needs its count. Write ReadArray(buffer, 1) for one value, or ReadArray(buffer, n) for n values");
		return ResultStatus::invalidParameter;
	}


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





	// Starts receiving one value through a pointer, as ReadArrayAsync(buffer, 1) does. A C array is refused below.
	template <typename Pointer>
	requires std::is_pointer_v<std::remove_cvref_t<Pointer>>
	inline ResultStatus ReadArrayAsync(Pointer&& buffer) {
		return ReadArrayAsync(buffer, 1U);
	}


	// A read longer than the 16-bit byte count of the ports is refused with outOfRange, and nothing is started.
	template <typename DataType>
	inline ResultStatus ReadArrayAsync(DataType* buffer, uint32 size) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint64 bytes = static_cast<uint64>(sizeof(DataType)) * size;
		if(bytes > maxCountedBytes) {
			return ResultStatus::outOfRange;
		}

		return ReadByteArrayAsync(reinterpret_cast<uint8*>(buffer), static_cast<uint16>(bytes));
	}


	// A C array needs its count, so that the number of values is written: ReadArrayAsync(buffer, n) starts n values.
	template <typename Array>
	requires std::is_array_v<std::remove_reference_t<Array>>
	inline ResultStatus ReadArrayAsync(Array&&) {
		static_assert(std::is_same_v<Array, void>, "AdcAdapter::ReadArrayAsync: a C array needs its count. Write ReadArrayAsync(buffer, 1) for one value, or ReadArrayAsync(buffer, n) for n values");
		return ResultStatus::invalidParameter;
	}


	template <typename DataType>
	inline ResultStatus ReadAsync(DataType &data) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ReadByteArrayAsync(reinterpret_cast<uint8*>(&data), sizeof(DataType));
	}





public:
	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}



	virtual ResultStatus ConfigRegularGroup(RegularParameters val, const std::initializer_list<RegularChannel>& regularGroup) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		injectedParameters = val;
		return ConfigInjectedGroup(injectedGroup);
	}


	// Starts the injected group. A software trigger starts a conversion now. An external trigger is armed, and the
	// conversion starts on its event. The end-of-sequence interrupt is enabled and calls onInterrupt(Irq::Injected, 0).
	virtual ResultStatus StartInjected() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Reads the result of injected rank 1 to 4. The rank is the position of the channel in the injected group.
	virtual Result<uint16> ReadInjected(uint8) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return { ResultStatus::notSupported };
	}


	// Starts the injected group, waits for its end within the timeout, then copies the result of each rank into out.
	// out must hold at least as many results as the group has channels.
	virtual ResultStatus ReadInjectedGroup(std::span<uint16>) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Sets the thresholds and the channels of one analog watchdog, clears its flag, and enables it and its interrupt. The
	// interrupt calls onInterrupt(Irq::Watchdog, number).
	virtual ResultStatus SetWatchdog(const WatchdogParameters &) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Disables one analog watchdog and its interrupt.
	virtual ResultStatus DisableWatchdog(uint8) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Enables or disables the end-of-sampling interrupt. The interrupt calls onInterrupt(Irq::Sampling, 0).
	virtual ResultStatus SetSamplingEvent(bool) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}




	// TODO: [VHAL] [ADC] [ADAPTER] [ADD SUPPORT] ConfigCommonSampling()
	// TODO: virtual ResultStatus ConfigCommonSampling(CCommonSampling commonSampling, uint32 maxSamplingTimeNs) = 0;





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


	virtual void SetDma(DmaHandleType *dmaAdapter) {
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


	// Converts the thresholds of a watchdog from result units at the current resolution into the units it compares.
	// compareBits is the width of the data the watchdog compares: the resolution for a watchdog on the right-aligned result,
	// 12 for a watchdog on the left-aligned 12-bit data, and 8 for the G4 watchdogs 2 and 3 (RM0440 Table 174). A watchdog
	// that compares more bits than the result has gets the thresholds shifted up. One that compares fewer must hold them
	// exactly: low is a multiple of 2^(n - compareBits), and high is one less than such a multiple, or FullScale. Any other
	// value is refused, never rounded.
	ResultStatus ConvertWatchdogThresholds(const WatchdogParameters &val, uint8 compareBits, uint16 &outLow, uint16 &outHigh) const {
		uint32 resolutionBits = static_cast<uint32>(static_cast<uint8>(parameters.resolution));
		uint32 fullScale = (1U << resolutionBits) - 1U;
		uint32 low = val.low;
		uint32 high = val.high == WatchdogParameters::FullScale ? fullScale : val.high;

		if (high > fullScale || low > high) {
			return ResultStatus::invalidParameter;
		}

		uint32 compared = static_cast<uint32>(compareBits);
		if (compared >= resolutionBits) {
			uint32 shiftUp = compared - resolutionBits;
			outLow = static_cast<uint16>(low << shiftUp);
			outHigh = static_cast<uint16>(high << shiftUp);
			return ResultStatus::ok;
		}

		uint32 shiftDown = resolutionBits - compared;
		uint32 dropped = (1U << shiftDown) - 1U;
		if ((low & dropped) != 0U || ((high + 1U) & dropped) != 0U) {
			return ResultStatus::invalidParameter;
		}

		outLow = static_cast<uint16>(low >> shiftDown);
		outHigh = static_cast<uint16>(high >> shiftDown);
		return ResultStatus::ok;
	}


	virtual inline uint8 GetResolutionByte() {
		return static_cast<uint8>(parameters.resolution) > 8 ? 2 : 1;
	}


};
