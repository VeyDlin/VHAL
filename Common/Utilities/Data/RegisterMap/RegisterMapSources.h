#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Result/ResultStatus.h>


// A user variable with static storage. check is optional: it returns true for a value a write may store.
template<typename ValueType>
struct VariableSource {
	using Value = ValueType;

	static constexpr bool kWritable = true;
	static constexpr bool kWritesThroughFunction = false;

	ValueType* target;
	bool (*check)(ValueType);


	ValueType Get() const {
		return *target;
	}


	ResultStatus Set(ValueType value) const {
		*target = value;
		return ResultStatus::ok;
	}


	bool Accepts(ValueType value) const {
		return check == nullptr || check(value);
	}
};


// A value read by a function, and optionally written by one. Settable is false for a read-only source.
template<typename ValueType, bool Settable>
struct ComputedSource {
	using Value = ValueType;

	static constexpr bool kWritable = Settable;
	static constexpr bool kWritesThroughFunction = Settable;

	ValueType (*get)();
	ResultStatus (*set)(ValueType);
	bool (*check)(ValueType);


	ValueType Get() const {
		return get();
	}


	ResultStatus Set(ValueType value) const {
		if constexpr (Settable) {
			return set(value);
		} else {
			return ResultStatus::accessError;
		}
	}


	bool Accepts(ValueType value) const {
		return check == nullptr || check(value);
	}
};


// A user variable. Variable(&x) or Variable(&x, &check).
template<typename ValueType>
constexpr VariableSource<ValueType> Variable(ValueType* target) {
	Require<"RegisterMap: a variable needs a target">(target != nullptr);
	return VariableSource<ValueType>{ target, nullptr };
}


template<typename ValueType>
constexpr VariableSource<ValueType> Variable(ValueType* target, bool (*check)(ValueType)) {
	Require<"RegisterMap: a variable needs a target">(target != nullptr);
	return VariableSource<ValueType>{ target, check };
}


// A read-only function source. Computed(&get).
template<typename ValueType>
constexpr ComputedSource<ValueType, false> Computed(ValueType (*get)()) {
	Require<"RegisterMap: a computed value needs a read function">(get != nullptr);
	return ComputedSource<ValueType, false>{ get, nullptr, nullptr };
}


// A function source with a write. Computed(&get, &set) or Computed(&get, &set, &check).
template<typename ValueType>
constexpr ComputedSource<ValueType, true> Computed(ValueType (*get)(), ResultStatus (*set)(ValueType)) {
	Require<"RegisterMap: a computed value needs a read function">(get != nullptr);
	Require<"RegisterMap: a computed value needs a set function">(set != nullptr);
	return ComputedSource<ValueType, true>{ get, set, nullptr };
}


template<typename ValueType>
constexpr ComputedSource<ValueType, true> Computed(ValueType (*get)(), ResultStatus (*set)(ValueType), bool (*check)(ValueType)) {
	Require<"RegisterMap: a computed value needs a read function">(get != nullptr);
	Require<"RegisterMap: a computed value needs a set function">(set != nullptr);
	return ComputedSource<ValueType, true>{ get, set, check };
}
