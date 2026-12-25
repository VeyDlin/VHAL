#pragma once
#include <Adapter/IAdapter.h>

#define VHAL_PGA_ADAPTER


template<typename HandleType>
class PgaAdapter : public IAdapter {
public:
	struct NegativeInputOption : IOption<uint8> {
		using IOption::IOption;
	};

	struct PositiveInputOption : IOption<uint8> {
		using IOption::IOption;
	};

	struct GainOption : IOption<uint8> {
		using IOption::IOption;
	};

	struct OutputOption : IOption<uint8> {
		using IOption::IOption;
	};

	struct Parameters {
		NegativeInputOption negativeInput = {};
		PositiveInputOption positiveInput = {};
		GainOption gain = {};
		OutputOption output = {};
	};


protected:
	HandleType *anacHandle = nullptr;
	Parameters parameters;

	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a PGA adapter through its base.
	~PgaAdapter() = default;


public:
	PgaAdapter() = default;
	PgaAdapter(HandleType *anac) : anacHandle(anac) {}

	virtual void SetParameters(Parameters val) = 0;
	virtual void Enable() = 0;
	virtual void Disable() = 0;
};
