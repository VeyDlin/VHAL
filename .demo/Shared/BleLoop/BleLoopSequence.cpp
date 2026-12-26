#include "BleLoopSequence.h"
#include <cstddef>


namespace BleLoop {


bool CheckNumbers(std::span<const uint32> arrivals, uint32 count, Reason& reason) {
	for (std::size_t index = 0U; index < arrivals.size(); index++) {
		uint32 value = arrivals[index];
		if (index < count && value == index) {
			continue;
		}

		// Every arrival before this one was the number at its index, so a value that is below the index or past the count was sent before.
		if (index >= count || value < index) {
			reason.Text("repeated ").Number(value).Text(" at arrival ").Number(static_cast<uint32>(index));
			return false;
		}

		// The value is above the index: the number at the index has not come yet. If it comes later, the two are out of order.
		for (std::size_t later = index + 1U; later < arrivals.size(); later++) {
			if (arrivals[later] == index) {
				reason.Text("out of order: number ").Number(static_cast<uint32>(index)).Text(" arrived after ").Number(value)
					.Text(" (arrival ").Number(static_cast<uint32>(index)).Text(")");
				return false;
			}
		}

		reason.Text("lost number ").Number(static_cast<uint32>(index)).Text(" (").Number(value).Text(" came at arrival ")
			.Number(static_cast<uint32>(index)).Text(")");
		return false;
	}

	if (arrivals.size() < count) {
		reason.Text("lost number ").Number(static_cast<uint32>(arrivals.size())).Text(" (only ")
			.Number(static_cast<uint32>(arrivals.size())).Text(" of ").Number(count).Text(" arrived)");
		return false;
	}

	return true;
}


}
