#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


// The source kinds: VariableSource, ComputedSource and FallibleSource. Each has Value, kWritable and kWritesThroughFunction, and a read
// (Get) and a write (Set) and a check (Accepts). A source kind that can fail its read has kReadCanFail true; a source without the
// member reads without failure. RegisterMapReadCanFail is the one place that reads the member, so a user's own source kind needs
// no change.


// True when the source's read can fail: its kReadCanFail member is true. A source without the member cannot fail.
template<typename Source>
constexpr bool RegisterMapReadCanFail() {
	if constexpr (requires { Source::kReadCanFail; }) {
		return Source::kReadCanFail;
	} else {
		return false;
	}
}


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


// A value read by a function that can fail, such as one that reads a device over a bus. The read returns a Result: a failed read gives its
// status to the protocol (a Modbus exception), and never a made-up value. Settable is false for a read-only source. A fallible source
// cannot be an Atomic() entry: its read would run in a critical section.
template<typename ValueType, bool Settable>
struct FallibleSource {
	using Value = ValueType;

	static constexpr bool kWritable = Settable;
	static constexpr bool kWritesThroughFunction = Settable;
	static constexpr bool kReadCanFail = true;

	Result<ValueType> (*get)();
	ResultStatus (*set)(ValueType);
	bool (*check)(ValueType);


	Result<ValueType> Get() const {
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


// A fallible read-only function source. Fallible(&get).
template<typename ValueType>
constexpr FallibleSource<ValueType, false> Fallible(Result<ValueType> (*get)()) {
	Require<"RegisterMap: a fallible value needs a read function">(get != nullptr);
	return FallibleSource<ValueType, false>{ get, nullptr, nullptr };
}


// A fallible function source with a write. Fallible(&get, &set) or Fallible(&get, &set, &check).
template<typename ValueType>
constexpr FallibleSource<ValueType, true> Fallible(Result<ValueType> (*get)(), ResultStatus (*set)(ValueType)) {
	Require<"RegisterMap: a fallible value needs a read function">(get != nullptr);
	Require<"RegisterMap: a fallible value needs a set function">(set != nullptr);
	return FallibleSource<ValueType, true>{ get, set, nullptr };
}


template<typename ValueType>
constexpr FallibleSource<ValueType, true> Fallible(Result<ValueType> (*get)(), ResultStatus (*set)(ValueType), bool (*check)(ValueType)) {
	Require<"RegisterMap: a fallible value needs a read function">(get != nullptr);
	Require<"RegisterMap: a fallible value needs a set function">(set != nullptr);
	return FallibleSource<ValueType, true>{ get, set, check };
}
