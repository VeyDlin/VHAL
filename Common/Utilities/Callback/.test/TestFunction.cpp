#include <VhalCheck.h>
#include <Utilities/Callback/Function.h>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>


// Host tests of Callback::Function: what it stores, how it is copied and reassigned, and the signatures it accepts. Calling an empty
// Function traps, so it is not called here.


namespace {


static_assert(sizeof(Callback::Function<void()>) == 3 * sizeof(void*), "a Function is its storage and one invoker pointer");
static_assert(std::is_trivially_copyable_v<Callback::Function<void()>>, "a Function is trivially copyable");
static_assert(std::is_trivially_copyable_v<Callback::Function<int(int), 32>>, "a Function with a larger capacity is trivially copyable");


enum class ResultStatus : std::uint8_t {
	Ok,
	Failed,
};


struct MoveOnlyValue {
	int value;

	explicit MoveOnlyValue(int initial)
		: value(initial) {
	}


	MoveOnlyValue(MoveOnlyValue&& other) = default;
	MoveOnlyValue& operator=(MoveOnlyValue&& other) = default;
	MoveOnlyValue(const MoveOnlyValue&) = delete;
	MoveOnlyValue& operator=(const MoveOnlyValue&) = delete;
};


int Twice(int value) {
	return value * 2;
}


void AddFive(int& value) {
	value += 5;
}


class Gauge {
public:
	int level = 4;


	Callback::Function<int()> Reader() {
		return [this]() {
			return level;
		};
	}
};


void CheckEmptyByDefaultAndFromNullptr() {
	Callback::Function<void()> empty;
	Callback::Function<void()> fromNull = nullptr;

	VHAL_CHECK(!empty);
	VHAL_CHECK(empty == nullptr);
	VHAL_CHECK(!fromNull);
	VHAL_CHECK(fromNull == nullptr);
}


void CheckOperatorBoolOfFilled() {
	Callback::Function<int(int)> square = [](int value) {
		return value * value;
	};

	VHAL_CHECK(static_cast<bool>(square));
	VHAL_CHECK(!(square == nullptr));
	VHAL_CHECK_EQ(square(3), 9);
}


void CheckCaptureless() {
	Callback::Function<int(int)> triple = [](int value) {
		return value * 3;
	};

	VHAL_CHECK_EQ(triple(4), 12);
}


void CheckThisCapture() {
	Gauge gauge;
	Callback::Function<int()> reader = gauge.Reader();

	VHAL_CHECK_EQ(reader(), 4);
	gauge.level = 9;
	VHAL_CHECK_EQ(reader(), 9);
}


void CheckTwoReferenceCaptures() {
	int first = 1;
	int second = 2;
	Callback::Function<void(int)> addBoth = [&first, &second](int delta) {
		first += delta;
		second += delta;
	};

	addBoth(10);
	VHAL_CHECK_EQ(first, 11);
	VHAL_CHECK_EQ(second, 12);
}


void CheckFreeFunctionAndPointer() {
	int (*pointer)(int) = Twice;
	Callback::Function<int(int)> byName = Twice;
	Callback::Function<int(int)> byPointer = pointer;

	VHAL_CHECK_EQ(byName(6), 12);
	VHAL_CHECK_EQ(byPointer(7), 14);
}


void CheckNullFunctionPointerIsEmpty() {
	int (*nullPointer)(int) = nullptr;
	Callback::Function<int(int)> fromNull = nullPointer;

	VHAL_CHECK(!fromNull);
	VHAL_CHECK(fromNull == nullptr);
}


void CheckMutableLambdaKeepsStateAndCopiesCountOnTheirOwn() {
	Callback::Function<int()> counter = [count = 0]() mutable {
		return ++count;
	};

	VHAL_CHECK_EQ(counter(), 1);
	VHAL_CHECK_EQ(counter(), 2);

	Callback::Function<int()> copy = counter;

	VHAL_CHECK_EQ(copy(), 3);
	VHAL_CHECK_EQ(copy(), 4);
	VHAL_CHECK_EQ(counter(), 3);
}


void CheckReassignFromLambdaToLambdaToNullptr() {
	Callback::Function<int(int)> fn = Twice;
	VHAL_CHECK_EQ(fn(5), 10);

	fn = [](int value) {
		return value + 100;
	};
	VHAL_CHECK_EQ(fn(1), 101);

	fn = nullptr;
	VHAL_CHECK(!fn);
	VHAL_CHECK(fn == nullptr);
}


void CheckEnumResult() {
	Callback::Function<ResultStatus(int)> classify = [](int value) {
		return value > 0 ? ResultStatus::Ok : ResultStatus::Failed;
	};

	VHAL_CHECK_EQ(classify(1), ResultStatus::Ok);
	VHAL_CHECK_EQ(classify(-1), ResultStatus::Failed);
}


void CheckBoolResult() {
	Callback::Function<bool()> ready = []() {
		return true;
	};

	VHAL_CHECK(ready());
}


void CheckVoidSignatureDiscardsIntResult() {
	int ran = 0;
	Callback::Function<void()> discard = [&ran]() {
		ran++;
		return 5;
	};

	discard();
	VHAL_CHECK_EQ(ran, 1);
}


void CheckReferenceArgumentIsChanged() {
	Callback::Function<void(int&)> add = AddFive;
	int total = 1;

	add(total);
	VHAL_CHECK_EQ(total, 6);
}


void CheckMoveOnlyArgumentIsForwarded() {
	Callback::Function<int(MoveOnlyValue)> take = [](MoveOnlyValue value) {
		return value.value;
	};

	VHAL_CHECK_EQ(take(MoveOnlyValue(7)), 7);
}


void CheckSpanArgumentIsForwarded() {
	Callback::Function<std::size_t(std::span<const std::uint8_t>)> size = [](std::span<const std::uint8_t> bytes) {
		return bytes.size();
	};
	const std::uint8_t data[3] = {1, 2, 3};

	VHAL_CHECK_EQ(size(std::span<const std::uint8_t>(data)), 3U);
}


}


int main() {
	CheckEmptyByDefaultAndFromNullptr();
	CheckOperatorBoolOfFilled();
	CheckCaptureless();
	CheckThisCapture();
	CheckTwoReferenceCaptures();
	CheckFreeFunctionAndPointer();
	CheckNullFunctionPointerIsEmpty();
	CheckMutableLambdaKeepsStateAndCopiesCountOnTheirOwn();
	CheckReassignFromLambdaToLambdaToNullptr();
	CheckEnumResult();
	CheckBoolResult();
	CheckVoidSignatureDiscardsIntResult();
	CheckReferenceArgumentIsChanged();
	CheckMoveOnlyArgumentIsForwarded();
	CheckSpanArgumentIsForwarded();

	return VhalCheck::Finish("TestFunction");
}
