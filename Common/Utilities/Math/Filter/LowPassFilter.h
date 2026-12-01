#pragma once
#include <VHAL.h>
#include <algorithm>
#include <Utilities/Math/IQMath/IQ.h>


template <RealType Type = float>
class LowPassFilter {
private:
	Type kx0 = 0;
	Type ky1 = 0;
	Type input = 0;
	Type output = 0;

	struct {
		Type frequencyTime = 10; // (1 / cutoffFrequency)
	  	Type samplingTime = 10;
	} in;

public:
  	LowPassFilter() {
			UpdateCoefficients();
		}

	LowPassFilter(Type frequencyTime, Type samplingTime) {
		in.frequencyTime = frequencyTime;
		in.samplingTime = samplingTime;
		UpdateCoefficients();
	}


	LowPassFilter& Set(Type data) {
		input = data;
		return *this;
	}

	LowPassFilter& Resolve() {
		output = (kx0 * input) + (ky1 * output);
		return *this;
	}


	Type Get() {
		return output;
	}


	// Sets the state to a value, so the next output moves from it and not from zero. A washout primes at its first measurement.
	LowPassFilter& Prime(Type value) {
		output = value;
		return *this;
	}


	// Changes the sampling time and keeps the cut-off frequency and the state. The coefficients follow the new time constant in samples,
	// so a filter whose loop changes rate stays at its cut-off frequency.
	LowPassFilter& SetSamplingTime(Type samplingTime) {
		in.samplingTime = samplingTime;
		UpdateCoefficients();
		return *this;
	}


private:
	void UpdateCoefficients() {
		Type timeConstant = in.frequencyTime / in.samplingTime;
		ky1 = timeConstant / (timeConstant + Type(1));
		kx0 = Type(1) / (timeConstant + Type(1));
	}
};