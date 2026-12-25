#pragma once
#include <Adapter/IAdapter.h>

#define VHAL_BOOST_ADAPTER


template<typename HandleType>
class BoostAdapter : public IAdapter {
public:
	struct VoltageSelectOption : IOption<uint8> { 
		using IOption::IOption; 
	};

	struct Parameters {
		VoltageSelectOption voltage = {};
		bool externalMode = false;
	};


protected:
	HandleType *anacHandle = nullptr;
	Parameters parameters;

	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a boost adapter through its base.
	~BoostAdapter() = default;


public:
	BoostAdapter() = default;
	BoostAdapter(HandleType *anac) : anacHandle(anac) {}

	virtual ResultStatus SetParameters(Parameters val) = 0;
	virtual void Enable() = 0;
	virtual void Disable() = 0;
	virtual void Standby(bool enable) = 0;
	virtual bool IsEnabled() = 0;
};
