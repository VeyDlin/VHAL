#pragma once
#include <Adapter/IAdapter.h>

#define VHAL_PMU_ADAPTER


template<typename HandleType>
class PMUAdapter : public IAdapter {
public:
	struct LvdThresholdOption : IOption<uint8> {
		using IOption::IOption;
	};


protected:
	HandleType *anacHandle = nullptr;

	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a PMU adapter through its base.
	~PMUAdapter() = default;


public:
	PMUAdapter() = default;
	PMUAdapter(HandleType *anac) : anacHandle(anac) {}

	// LVD
	virtual void SetLvdThreshold(LvdThresholdOption threshold) = 0;
	virtual void EnableLvd(bool enable) = 0;
	virtual bool GetLvdStatus() const = 0;

	// Temperature protection
	virtual void EnableTemperatureProtection(bool enable) = 0;
	virtual bool GetTemperatureAlert() const = 0;

	// Bandgap
	virtual void EnableBandgap(bool enable) = 0;
};
