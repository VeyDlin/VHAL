// expect: the required expression 'manager.Take(size, alignment)' is invalid
// one error
#include <Utilities/Memory/ManagedHeap.h>

class NoAlignment {
public:
	void* Take(std::size_t size);
	void Give(void* data, std::size_t size);
};

Memory::ManagedHeap<NoAlignment, 4>* heap = nullptr;
