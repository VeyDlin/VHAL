#pragma once
#include <Adapter/BLEAdapter.h>
#include <cstring>


// A read-only characteristic whose value is a text in flash, such as a manufacturer name. The table keeps the pointer, not a copy, so
// the text must outlive the characteristic: pass a string literal. nullptr is an empty value, and the owner decides whether to put the
// characteristic in its service.
class ConstantTextCharacteristic : public BLEAdapter::Characteristic {
public:
	ConstantTextCharacteristic(BLEAdapter::Uuid uuid, const char *text)
		: BLEAdapter::Characteristic(
			uuid,
			{ .read = true },
			reinterpret_cast<const uint8 *>(text != nullptr ? text : ""),
			static_cast<uint16>(text != nullptr ? std::strlen(text) : 0)
		) {
	}
};
