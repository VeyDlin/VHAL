#pragma once
#include <Drivers/Thermistor/Result.h>
#include <Utilities/DataTypes.h>


namespace Thermistor {


// The one helper of the module: an ADC code through a divider to a temperature through a curve. A fault of the divider or of the
// curve is returned as it is.
template<typename Curve, typename Input>
constexpr Result<typename Curve::ValueType> Read(const Curve& curve, const Input& input, uint16 code) {
	const Result<typename Curve::ValueType> ohms = input.FromCode(code);
	if (ohms.IsErr()) {
		return Result<typename Curve::ValueType>(ohms.Error());
	}
	return curve.Temperature(ohms.Value());
}


// The same read with an explicit bit count, for a divider whose stored bit count is not the one in use.
template<typename Curve, typename Input>
constexpr Result<typename Curve::ValueType> Read(const Curve& curve, const Input& input, uint16 code, uint8 bits) {
	const Result<typename Curve::ValueType> ohms = input.FromCode(code, bits);
	if (ohms.IsErr()) {
		return Result<typename Curve::ValueType>(ohms.Error());
	}
	return curve.Temperature(ohms.Value());
}


}
