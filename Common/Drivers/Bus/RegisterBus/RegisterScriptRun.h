#pragma once
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterFailure.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <span>


// The interpreter of a register script. The bus and the image are type-erased, so one body serves every bus and image. The body
// is a template on the set of ops the script uses and on whether it reads the image, so a program links only the ops its scripts
// use. The read and write helpers and the masked compare are shared by every op that needs them.
//
//   RegisterFailure failure = RunScript<OpsOf(Table), UsesImageOf(Table)>(Table.Bytes(), RefOf(bus), image.View());
//
// A pass returns the row count, pair 0 and status ok. A failure returns the row's index, the pair inside a write list, and the
// status. A script that reads an image slot or writes an image run passes the image's View(); a script with a BurstRead that
// targets a caller span passes a view whose buffer is that span. A view with no image and no buffer is enough for a script that
// only writes and delays.


struct RegisterBusRef {
	void* context;
	ResultStatus (*read)(void* context, RegisterRef where, std::span<uint8> in);
	ResultStatus (*write)(void* context, RegisterRef where, std::span<const uint8> out);
};


template<RegisterBus Bus>
constexpr RegisterBusRef RefOf(Bus& bus) {
	return RegisterBusRef{
		&bus,
		+[](void* context, RegisterRef where, std::span<uint8> in) -> ResultStatus {
			return static_cast<Bus*>(context)->ReadRegs(where, in);
		},
		+[](void* context, RegisterRef where, std::span<const uint8> out) -> ResultStatus {
			return static_cast<Bus*>(context)->WriteRegs(where, out);
		}
	};
}


namespace ScriptRun {


// The packed row reader: a cursor over the stream after the head. The length of a row comes from its kind, so the cursor moves by
// the row, not by a struct size. The 16-bit row fields are big-endian; the head length is the only little-endian field.
struct Cursor {
	const uint8* at;
	const uint8* end;


	bool Byte(uint8& out) {
		if (at >= end) {
			return false;
		}
		out = *at++;
		return true;
	}


	bool BigWord(uint16& out) {
		if (static_cast<std::size_t>(end - at) < 2) {
			return false;
		}
		out = static_cast<uint16>((static_cast<uint16>(at[0]) << 8) | at[1]);
		at += 2;
		return true;
	}


	bool Bytes(std::span<uint8> out) {
		if (static_cast<std::size_t>(end - at) < out.size()) {
			return false;
		}
		for (std::size_t index = 0; index < out.size(); index++) {
			out[index] = at[index];
		}
		at += out.size();
		return true;
	}


	bool Span(std::size_t count, std::span<const uint8>& out) {
		if (static_cast<std::size_t>(end - at) < count) {
			return false;
		}
		out = std::span<const uint8>(at, count);
		at += count;
		return true;
	}


	bool Address(uint8 width, uint16& out) {
		if (width == 1) {
			uint8 value = 0;
			if (!Byte(value)) {
				return false;
			}
			out = value;
			return true;
		}
		return BigWord(out);
	}
};


inline ResultStatus WriteValue(RegisterBusRef bus, RegisterRef where, std::span<const uint8> value) {
	return bus.write(bus.context, where, value);
}


inline ResultStatus ReadValue(RegisterBusRef bus, RegisterRef where, std::span<uint8> in) {
	return bus.read(bus.context, where, in);
}


inline bool Matches(std::span<const uint8> read, std::span<const uint8> value, std::span<const uint8> mask) {
	for (std::size_t index = 0; index < value.size(); index++) {
		if (((read[index] ^ value[index]) & mask[index]) != 0) {
			return false;
		}
	}
	return true;
}


// The value of a write or a verified write: a constant in the row, or a slot of the image. A slot's width must be the row's value
// width; a slot that is not in the image or a view without an image is refused before any bus access.
inline ResultStatus ReadSource(Cursor& cursor, RegisterImageView& image, bool fromImage, std::span<uint8> value) {
	if (!fromImage) {
		return cursor.Bytes(value) ? ResultStatus::ok : ResultStatus::invalidData;
	}

	uint8 slot = 0;
	if (!cursor.Byte(slot)) {
		return ResultStatus::invalidData;
	}
	if (image.readSlot == nullptr) {
		return ResultStatus::notSupported;
	}
	uint8 width = image.readSlot(image.context, slot, value);
	return width == value.size() ? ResultStatus::ok : ResultStatus::invalidParameter;
}


}


template<uint16 OpMask, bool UsesImage>
RegisterFailure RunScript(std::span<const uint8> script, RegisterBusRef bus, RegisterImageView image) {
	if (script.size() < 4) {
		return RegisterFailure{ 0, 0, ResultStatus::invalidParameter };
	}

	uint16 declared = static_cast<uint16>(script[2] | (static_cast<uint16>(script[3]) << 8));
	if (static_cast<std::size_t>(declared) + 4 != script.size()) {
		return RegisterFailure{ 0, 0, ResultStatus::invalidParameter };
	}

	uint8 device = script[0];
	RegisterTable table = static_cast<RegisterTable>(script[1]);
	ScriptRun::Cursor cursor{ script.data() + 4, script.data() + script.size() };
	uint16 index = 0;
	std::size_t bufferUsed = 0;

	while (cursor.at < cursor.end) {
		uint8 kind = 0;
		if (!cursor.Byte(kind)) {
			return RegisterFailure{ index, 0, ResultStatus::invalidData };
		}

		uint8 op = static_cast<uint8>(kind >> 4);
		bool fromImage = (kind & 0x08) != 0;
		bool interval = (kind & 0x04) != 0;
		uint8 valueWidth = (kind & 0x02) != 0 ? 2 : 1;
		uint8 addressWidth = (kind & 0x01) != 0 ? 2 : 1;
		std::array<uint8, 2> value{};
		std::array<uint8, 2> mask{};
		std::span<uint8> valueBytes(value.data(), valueWidth);
		std::span<uint8> maskBytes(mask.data(), valueWidth);
		RegisterRef where{ device, 0, addressWidth, table };
		uint8 pair = 0;
		ResultStatus status = ResultStatus::ok;

		bool hasAddress = op != static_cast<uint8>(ScriptOp::delay) && op != static_cast<uint8>(ScriptOp::writeList);
		if (hasAddress) {
			if (!cursor.Address(addressWidth, where.address)) {
				return RegisterFailure{ index, 0, ResultStatus::invalidData };
			}
		}

		switch (op) {
			case static_cast<uint8>(ScriptOp::write):
			case static_cast<uint8>(ScriptOp::bank): {
				if constexpr ((OpMask & ((1u << static_cast<uint8>(ScriptOp::write)) | (1u << static_cast<uint8>(ScriptOp::bank)))) != 0) {
					if (fromImage && !UsesImage) {
						return RegisterFailure{ index, 0, ResultStatus::notSupported };
					}
					status = ScriptRun::ReadSource(cursor, image, fromImage, valueBytes);
					if (status == ResultStatus::ok) {
						status = ScriptRun::WriteValue(bus, where, valueBytes);
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::writeVerified): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::writeVerified))) != 0) {
					if (fromImage && !UsesImage) {
						return RegisterFailure{ index, 0, ResultStatus::notSupported };
					}
					status = ScriptRun::ReadSource(cursor, image, fromImage, valueBytes);
					if (status == ResultStatus::ok && !cursor.Bytes(maskBytes)) {
						status = ResultStatus::invalidData;
					}
					if (status == ResultStatus::ok) {
						status = ScriptRun::WriteValue(bus, where, valueBytes);
					}
					if (status == ResultStatus::ok) {
						std::array<uint8, 2> in{};
						status = ScriptRun::ReadValue(bus, where, std::span<uint8>(in.data(), valueWidth));
						if (status == ResultStatus::ok && !ScriptRun::Matches(std::span<const uint8>(in.data(), valueWidth), valueBytes, maskBytes)) {
							status = ResultStatus::writeError;
						}
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::expect): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::expect))) != 0) {
					if (!cursor.Bytes(valueBytes) || !cursor.Bytes(maskBytes)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					std::array<uint8, 2> in{};
					status = ScriptRun::ReadValue(bus, where, std::span<uint8>(in.data(), valueWidth));
					if (status == ResultStatus::ok && !ScriptRun::Matches(std::span<const uint8>(in.data(), valueWidth), valueBytes, maskBytes)) {
						status = ResultStatus::notRecognized;
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::modify): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::modify))) != 0) {
					if (!cursor.Bytes(maskBytes) || !cursor.Bytes(valueBytes)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					for (uint8 byte = 0; byte < valueWidth; byte++) {
						if ((value[byte] & static_cast<uint8>(~mask[byte])) != 0) {
							return RegisterFailure{ index, 0, ResultStatus::invalidParameter };
						}
					}
					std::array<uint8, 2> in{};
					status = ScriptRun::ReadValue(bus, where, std::span<uint8>(in.data(), valueWidth));
					if (status == ResultStatus::ok) {
						for (uint8 byte = 0; byte < valueWidth; byte++) {
							in[byte] = static_cast<uint8>((in[byte] & static_cast<uint8>(~mask[byte])) | (value[byte] & mask[byte]));
						}
						status = ScriptRun::WriteValue(bus, where, std::span<const uint8>(in.data(), valueWidth));
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::delay): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::delay))) != 0) {
					uint16 ms = 0;
					if (!cursor.BigWord(ms)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					System::DelayMs(ms);
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::poll): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::poll))) != 0) {
					if (!cursor.Bytes(valueBytes) || !cursor.Bytes(maskBytes)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					uint16 timeoutMs = 0;
					if (!cursor.BigWord(timeoutMs)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					uint16 intervalUs = 0;
					if (interval && !cursor.BigWord(intervalUs)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}

					uint64 since = System::GetMs();
					for (;;) {
						std::array<uint8, 2> in{};
						status = ScriptRun::ReadValue(bus, where, std::span<uint8>(in.data(), valueWidth));
						if (status != ResultStatus::ok) {
							break;
						}
						if (ScriptRun::Matches(std::span<const uint8>(in.data(), valueWidth), valueBytes, maskBytes)) {
							break;
						}
						if (Ticks::Exceeded(System::GetMs(), since, static_cast<uint64>(timeoutMs))) {
							status = ResultStatus::timeout;
							break;
						}
						if (interval) {
							System::DelayUs(intervalUs);
						}
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::burstRead): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::burstRead))) != 0) {
					uint8 count = 0;
					if (!cursor.Byte(count)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					if (fromImage) {
						if constexpr (UsesImage) {
							uint8 run = 0;
							if (!cursor.Byte(run)) {
								return RegisterFailure{ index, 0, ResultStatus::invalidData };
							}
							if (image.buffer.size() < count || image.writeRun == nullptr) {
								return RegisterFailure{ index, 0, ResultStatus::invalidParameter };
							}
							std::span<uint8> staging = image.buffer.first(count);
							status = ScriptRun::ReadValue(bus, where, staging);
							if (status == ResultStatus::ok) {
								status = image.writeRun(image.context, run, staging);
							}
						} else {
							return RegisterFailure{ index, 0, ResultStatus::notSupported };
						}
					} else {
						if (image.buffer.size() - bufferUsed < count) {
							return RegisterFailure{ index, 0, ResultStatus::invalidParameter };
						}
						std::span<uint8> destination = image.buffer.subspan(bufferUsed, count);
						status = ScriptRun::ReadValue(bus, where, destination);
						if (status == ResultStatus::ok) {
							bufferUsed += count;
						}
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::burstWrite): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::burstWrite))) != 0) {
					uint8 count = 0;
					if (!cursor.Byte(count)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					std::span<const uint8> data;
					if (!cursor.Span(count, data)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					status = ScriptRun::WriteValue(bus, where, data);
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			case static_cast<uint8>(ScriptOp::writeList): {
				if constexpr ((OpMask & (1u << static_cast<uint8>(ScriptOp::writeList))) != 0) {
					uint8 count = 0;
					if (!cursor.Byte(count)) {
						return RegisterFailure{ index, 0, ResultStatus::invalidData };
					}
					for (; pair < count; pair++) {
						RegisterRef pairWhere{ device, 0, addressWidth, table };
						if (!cursor.Address(addressWidth, pairWhere.address) || !cursor.Bytes(valueBytes)) {
							return RegisterFailure{ index, pair, ResultStatus::invalidData };
						}
						status = ScriptRun::WriteValue(bus, pairWhere, valueBytes);
						if (status != ResultStatus::ok) {
							break;
						}
					}
				} else {
					return RegisterFailure{ index, 0, ResultStatus::notSupported };
				}
				break;
			}
			default:
				return RegisterFailure{ index, 0, ResultStatus::notSupported };
		}

		if (status != ResultStatus::ok) {
			return RegisterFailure{ index, pair, status };
		}
		index++;
	}

	return RegisterFailure{ index, 0, ResultStatus::ok };
}
