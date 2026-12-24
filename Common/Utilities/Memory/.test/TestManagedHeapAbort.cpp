#include <Utilities/Memory/ManagedHeap.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>


// The debug assertion of ManagedHeap: a block that the manager gives off its alignment stops the heap. The assertion is compiled in
// when NDEBUG is not defined, which is the build of the host tests. System::Abort ends the program with exit code 0, the outcome that
// this test expects. When the call returns, the assertion did not run, and the program exits with 1.


void System::Abort(const char*, const char*, uint32) {
	std::printf("expected abort: a block that is not aligned as asked\n");
	std::exit(0);
}


// Gives a block one byte past an aligned start, so it is not aligned to 8.
class MisalignedManager {
private:
	alignas(64) static inline std::uint8_t storage[64] = {};


public:
	void* Take(std::size_t, std::size_t) {
		return storage + 1;
	}


	void Give(void*, std::size_t) {
	}
};


int main() {
	MisalignedManager manager;
	Memory::ManagedHeap<MisalignedManager, 2> heap(manager);
	heap.Allocate(8);

	std::printf("the misaligned block did not stop the heap\n");
	return 1;
}
