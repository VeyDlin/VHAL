#pragma once


namespace Estimation {


// The rules of a builder, evaluated at the point of the estimator's definition: the finished configuration is checked by its Check, and
// returned. Every estimator of the folder takes its configuration this way, so a refused configuration fails at the definition.
template<typename Config>
constexpr Config Checked(Config value) {
	value.Check();
	return value;
}


}
