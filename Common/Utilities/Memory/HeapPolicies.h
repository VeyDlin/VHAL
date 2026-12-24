#pragma once

namespace Memory {


struct NoLock {
	static void Lock() {
	}


	static void Unlock() {
	}
};


// Called when a request cannot be met. The default does nothing.
struct NoOom {
	static void Notify() {
	}
};


// Calls Handler when a request cannot be met.
template <void (*Handler)()>
struct OomHandler {
	static void Notify() {
		Handler();
	}
};


}
