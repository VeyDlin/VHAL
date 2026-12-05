#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <cstdint>
#include <deque>
#include <random>


// Host tests of RingBuffer in the singleWriterOverwrite mode against a model: seeded random pushes and reads, where the model keeps
// the newest Capacity values and the places that nothing has been written into read zero. The capacities include 1, where every push
// overwrites the only place, and 255, where the index wraps many times.


namespace {


template <uint16 Capacity>
void RunModel(uint32 seed, uint32 steps) {
	RingBuffer<uint8, Capacity, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
	std::deque<uint8> held;  // the newest pushes, oldest first
	std::mt19937 random(seed);
	uint8 nextValue = 1;

	for (uint32 step = 0; step < steps; step++) {
		uint32 operation = random() % 8;
		if (operation < 5) {
			uint8 value = nextValue;
			nextValue++;

			uint8* pointer = &value;
			if (operation == 0) {
				VHAL_CHECK(ring.TryPush(value));
			} else if (operation == 1) {
				VHAL_CHECK_EQ(ring.Push(pointer), ResultStatus::ok);
			} else {
				VHAL_CHECK_EQ(ring.Push(value), ResultStatus::ok);
			}

			if (held.size() == Capacity) {
				held.pop_front();
			}
			held.push_back(value);
		} else {
			for (uint16 index = 0; index < Capacity; index++) {
				uint8 expected = 0;
				if (index < held.size()) {
					expected = held[held.size() - 1 - index];
				}
				VHAL_CHECK_EQ(ring.Newest(index), expected);
			}
		}
	}

	// The last window is exact.
	for (uint16 index = 0; index < Capacity; index++) {
		uint8 expected = 0;
		if (index < held.size()) {
			expected = held[held.size() - 1 - index];
		}
		VHAL_CHECK_EQ(ring.Newest(index), expected);
	}
}


template <uint16 Capacity>
void RunAtCapacity(uint32 seed) {
	RunModel<Capacity>(seed, 3000);
}


}


int main() {
	RunAtCapacity<1>(1000);
	RunAtCapacity<2>(2000);
	RunAtCapacity<3>(3000);
	RunAtCapacity<5>(4000);
	RunAtCapacity<7>(5000);
	RunAtCapacity<16>(6000);
	RunAtCapacity<255>(7000);

	return VhalCheck::Finish("TestRingOverwriteModel");
}
