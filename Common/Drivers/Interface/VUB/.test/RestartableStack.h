#pragma once
#include <memory>
#include <utility>


// A stack that a test restarts: the old object is destroyed by reset or by a new emplace, and a new one is built in its place. It holds
// the object in a unique_ptr. A std::optional of a stack is not used: GCC 14 at -O2 reports a false maybe-uninitialized read of the stack's
// link in the destructor of the payload that the optional's emplace replaces.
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
