#pragma once
#include <memory>
#include <utility>


// A stack that a test restarts: the old object is destroyed by reset or by a new emplace, and a new one is built in its place. It holds
// the object in a unique_ptr, because GCC 14 at -O2 gives a false maybe-uninitialized warning for the stack's link in the destructor of
// the payload that a std::optional's emplace replaces.
template<typename StackType>
class RestartableOf {
public:
	template<typename... Arguments>
	void emplace(Arguments&&... arguments) {
		object = std::make_unique<StackType>(std::forward<Arguments>(arguments)...);
	}


	void reset() {
		object.reset();
	}


	StackType& operator*() {
		return *object;
	}


	StackType* operator->() {
		return object.get();
	}


private:
	std::unique_ptr<StackType> object;
};
