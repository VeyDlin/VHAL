// winbase.h defines a Win16 GetFreeSpace macro. A program that includes it first must still get the GetFreeSpace members of the ring
// and of the timed ring from the Buffer and VUB headers. The test includes windows.h before those headers, and it runs its checks on
// Windows only: on other hosts it builds and passes with no check.

#if defined(_WIN32)
#include <windows.h>
#endif

#include <VHAL.h>
#include <VhalCheck.h>
#include <Drivers/Interface/VUB/Storage.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>


#if defined(_WIN32)

// The headers switch the macro off around their own declarations and restore it after them. The calls below are written with the macro
// off, as the headers write theirs.
#pragma push_macro("GetFreeSpace")
#undef GetFreeSpace


// A ring of four elements has four free slots, and one push takes one of them.
void RingFreeSpaceAfterWindows() {
	RingBuffer<uint8, 4> ring;
	VHAL_CHECK_EQ(ring.GetFreeSpace(), static_cast<uint16>(4));
	VHAL_CHECK(ring.Push(static_cast<uint8>(1)) == ResultStatus::ok);
	VHAL_CHECK_EQ(ring.GetFreeSpace(), static_cast<uint16>(3));
}


// The timed ring of four bytes has the same count of free slots, and its push takes a byte and its stamp.
void TimedRingFreeSpaceAfterWindows() {
	VUB::TimedRing<4> ring;
	VHAL_CHECK_EQ(ring.GetFreeSpace(), static_cast<uint16>(4));
	VHAL_CHECK(ring.Push(static_cast<uint8>(1), 0) == ResultStatus::ok);
	VHAL_CHECK_EQ(ring.GetFreeSpace(), static_cast<uint16>(3));
}


#pragma pop_macro("GetFreeSpace")

#endif


int main() {
#if defined(_WIN32)
	RingFreeSpaceAfterWindows();
	TimedRingFreeSpaceAfterWindows();
#endif

	return VhalCheck::Finish("TestWindowsGetFreeSpace");
}
