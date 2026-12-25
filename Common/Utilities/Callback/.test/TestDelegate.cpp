#include <Utilities/Callback/Delegate.h>
#include <cstdio>
#include <type_traits>

namespace {


int failures = 0;


void Expect(bool condition, const char* name) {
	if (!condition) {
		std::printf("FAILED: %s\n", name);
		failures++;
	}
}


int freeValue = 0;


void RecordFree(int value) {
	freeValue = value;
}


struct Counter {
	int total = 0;

	void Add(int value) {
		total += value;
	}

	int Read() const {
		return total;
	}
};


void RawAdd(void* context, int value) {
	static_cast<Counter*>(context)->Add(value);
}


struct Recorder {
	int plain = 0;
	mutable int total = 0;

	void Add(int value) {
		plain += value;
	}

	void AddNoexcept(int value) noexcept {
		plain += value;
	}

	void AddConst(int value) const {
		total += value;
	}

	void AddConstNoexcept(int value) const noexcept {
		total += value;
	}

	int Read() const {
		return total;
	}

	int ReadNoexcept() const noexcept {
		return total;
	}
};


struct Derived : Recorder {
};


}


int main() {
	Callback::Delegate<void(int)> empty;
	Expect(!static_cast<bool>(empty), "default delegate is empty");

	Callback::Delegate<void(int)> free = Callback::Delegate<void(int)>::Bind<&RecordFree>();
	free(7);
	Expect(freeValue == 7, "free function is called");

	Counter counter;
	Callback::Delegate<void(int)> member = Callback::Delegate<void(int)>::Bind<Counter, &Counter::Add>(&counter);
	member(3);
	member(4);
	Expect(counter.total == 7, "member function is called on its object");

	Counter constCounter;
	constCounter.total = 5;
	Callback::Delegate<int()> reader = Callback::Delegate<int()>::Bind<Counter, &Counter::Read>(&constCounter);
	Expect(reader() == 5, "const member function is called");

	Counter raw;
	Callback::Delegate<void(int)> rawDelegate = Callback::Delegate<void(int)>::FromRaw(RawAdd, &raw);
	rawDelegate(9);
	Expect(raw.total == 9, "raw stub gets its context");

	Expect(member == member, "a delegate equals itself");
	Expect(member != free, "delegates with different targets differ");

	member.Reset();
	Expect(!static_cast<bool>(member), "Reset empties the delegate");

	Recorder recorder;
	auto plainBound = Callback::BindMember<&Recorder::Add>(&recorder);
	plainBound(4);
	Expect(recorder.plain == 4, "BindMember calls a member function on its object");
	Expect(plainBound == Callback::Delegate<void(int)>::Bind<Recorder, &Recorder::Add>(&recorder),
		"BindMember gives the same delegate as the long form");

	Expect(std::is_same_v<decltype(Callback::BindMember<&Recorder::Add>(&recorder)), Callback::Delegate<void(int)>>,
		"BindMember returns a Delegate of the member's signature");

	auto noexceptBound = Callback::BindMember<&Recorder::AddNoexcept>(&recorder);
	noexceptBound(5);
	Expect(recorder.plain == 9, "BindMember accepts a noexcept member");
	Expect(std::is_same_v<decltype(noexceptBound), Callback::Delegate<void(int)>>, "a noexcept member has the plain delegate type");

	auto constBound = Callback::BindMember<&Recorder::AddConst>(&recorder);
	constBound(6);
	Expect(recorder.total == 6, "BindMember accepts a const member");

	auto constNoexceptBound = Callback::BindMember<&Recorder::AddConstNoexcept>(&recorder);
	constNoexceptBound(7);
	Expect(recorder.total == 13, "BindMember accepts a const noexcept member");

	const Recorder& constRecorder = recorder;
	auto readBound = Callback::BindMember<&Recorder::Read>(&constRecorder);
	Expect(readBound() == 13, "BindMember binds a const member to a const object");
	Expect(std::is_same_v<decltype(readBound), Callback::Delegate<int()>>, "a const member returns a Delegate of its signature");

	auto readNoexceptBound = Callback::BindMember<&Recorder::ReadNoexcept>(&constRecorder);
	Expect(readNoexceptBound() == 13, "BindMember accepts a const noexcept member on a const object");

	Derived derived;
	auto derivedBound = Callback::BindMember<&Recorder::Add>(&derived);
	derivedBound(2);
	Expect(derived.plain == 2, "BindMember accepts an object of a class derived from the member's class");

	if (failures != 0) {
		std::printf("%d Delegate check(s) failed\n", failures);
		return 1;
	}

	std::printf("TestDelegate: all checks passed\n");
	return 0;
}
