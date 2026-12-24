// expect: the required expression 'manager.Give(data, size)' is invalid
// one error
#include <Utilities/Memory/ManagedHeap.h>

class NoGive {
public:
	void* Take(std::size_t size, std::size_t alignment);
};

Memory::ManagedHeap<NoGive, 4>* heap = nullptr;
