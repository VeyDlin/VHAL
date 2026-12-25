#pragma once
#include "AciProtocol.h"
#include <Adapter/BleAdapter.h>
#include <cstring>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Turns the GATT table of the adapter into the setup messages the nRF8001 reads at start. The format is the one the old driver
// writes at run time (nRF8001.h:254 to :798), with the same block types, the same field offsets and the same counts. Each
// message is passed to the sink in order, so no buffer holds the whole setup. The table is not changed.
//
// The message order is the old driver's: the base messages (nRF8001.h:262 to :313), the attributes, a terminator, the local
// pipes (nRF8001.h:665 to :715), and the CRC of every message before it (nRF8001.h:794 to :798). The attributes come in two parts.
// First the five the old BLEPeripheral puts before the application's table (BLEPeripheral.h:55 to :59 and :457 to :462 at
// d693b65): the Generic Access service with the device name and the appearance, and the Generic Attribute service with Service
// Changed. Then the application's services, in table order (service, characteristic, its value, its notification configuration,
// its descriptors; nRF8001.h:322 to :569). Handles count from 1 through both parts, so the first handle of the table is 10. The
// local pipe of each piped characteristic is numbered in the order broadcast, notify, indicate, write without response, write,
// read (nRF8001.h:363 to :396): the stack's pipes come first, 1 to 3, and the table's follow from 4.
//
// Not written, because the contract cannot express it: the remote blocks (the chip is a peripheral only) and the custom 128-bit
// UUID blocks (the local 128-bit UUIDs are written inline, as the old driver does). The advertising data is not sent as a
// whole: the contract passes raw advertising data after the setup, so the setup holds the name in the scan response and at
// most one service UUID as the advertising element (nRF8001.h:280 to :305 at d693b65, see Options).
class AciSetup {
public:
	// The pipes and the handles of one piped characteristic. A pipe of 0 is not present; the pipes start at 1.
	struct Binding {
		BleAdapter::Characteristic *characteristic = nullptr;
		uint16 valueHandle = 0;
		uint16 configHandle = 0;
		uint8 notifyPipe = 0;
		uint8 indicatePipe = 0;
		uint8 writeWithoutResponsePipe = 0;
		uint8 writePipe = 0;
		uint8 readPipe = 0;
	};


	struct Options {
		const char *name = nullptr;        // The device name for the scan response; the name is truncated to 20 bytes.
		uint8 nameLength = 0;
		bool bonding = false;              // Encrypted access needs it.
		uint16 appearance = 0;             // The value of the Appearance characteristic (2A01h), sent little-endian.

		// The service UUID of the advertising element, or empty for none. The UUID must be a service of the table; the caller
		// checks that. The element is the one the old driver writes when it has advertisement data (nRF8001.h:280 to :305).
		BleAdapter::Uuid advertisingServiceUuid = {};
	};


	// Largest data of a message that the table produces: an attribute value, or the name record of the scan response.
	static constexpr uint8 maxNameRecord = AciProtocol::maxPipeTxData;

	// The chip's pipe count limit, aci.h:63 (ACI_DEVICE_MAX_PIPES).
	static constexpr uint8 aciMaxPipes = 62;

	// The largest value a table holds: the value declaration carries the capacity in one byte (nRF8001.h:462).
	static constexpr uint16 maxValueSize = 255;


private:
	// Keeps the running CRC and the sink together, so each message is checksummed once on its way out.
	template <typename Sink>
	struct Emitter {
		Sink &sink;
		uint16 crc;
	};


	// Property bytes of the characteristic declaration and of the pipe block, aci.h and the Bluetooth property bits.
	static constexpr uint8 propertyRead = 0x02;
	static constexpr uint8 propertyWriteWithoutResponse = 0x04;
	static constexpr uint8 propertyWrite = 0x08;
	static constexpr uint8 propertyNotify = 0x10;
	static constexpr uint8 propertyIndicate = 0x20;

	// The attribute types the declarations carry, BLEAttribute.h:4 and :5.
	static constexpr uint16 typeService = 0x2800;
	static constexpr uint16 typeCharacteristic = 0x2803;
	static constexpr uint16 typeClientCharacteristicConfiguration = 0x2902;

	// The attributes of the stack, BLEPeripheral.h:82 to :89 at d693b65.
	static constexpr uint16 typeGenericAccessService = 0x1800;
	static constexpr uint16 typeGenericAttributeService = 0x1801;
	static constexpr uint16 typeDeviceName = 0x2A00;
	static constexpr uint16 typeAppearance = 0x2A01;
	static constexpr uint16 typeServicesChanged = 0x2A05;

	// The capacities of the stack's values: the device name holds 19 bytes (BLEPeripheral.h:83), the appearance 2 (:84), and
	// Service Changed 4 (:86). The name is cut to the capacity.
	static constexpr uint8 deviceNameCapacity = 19;
	static constexpr uint8 appearanceCapacity = 2;
	static constexpr uint8 servicesChangedCapacity = 4;

	// The stack has three characteristics, and each one is piped: the device name and the appearance read, Service Changed indicates.
	static constexpr uint8 stackCharacteristicCount = 3;
	static constexpr uint8 stackPipedCharacteristics = 3;
	static constexpr uint8 stackPipeCount = 3;

	// The base messages of the setup, nRF8001.h:32 to :74, copied as the old driver writes them. Each row is one message: the
	// length byte, the opcode 06h, the block type with the offset, then the data. The rows are padded with zeros to 32 bytes.
	static constexpr uint8 baseMessages[7][AciProtocol::maxFrameSize] = {
		{ 0x07, 0x06, 0x00, 0x00, 0x03, 0x02, 0x41, 0xfe },
		{ 0x1f, 0x06, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x06, 0x00, 0x06,
		  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
		{ 0x1f, 0x06, 0x10, 0x1c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x03, 0x90, 0x00, 0xff },
		{ 0x1f, 0x06, 0x10, 0x38, 0xff, 0xff, 0x02, 0x58, 0x0a, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		  0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x01, 0x02, 0x01, 0x02 },
		{ 0x05, 0x06, 0x10, 0x54, 0x00, 0x02 },
		{ 0x19, 0x06, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		  0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
		{ 0x19, 0x06, 0x70, 0x16, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		  0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
	};


public:
	// Checks the table: the sizes the setup can hold, the access levels the chip has, and the attributes the stack owns.
	// Returns notSupported for what the chip cannot do, and invalidParameter for a table the stack refuses.
	static ResultStatus Validate(BleAdapter::Service *services, const Options &options, uint8 bindingCapacity) {
		uint8 pipedCharacteristics = 0;
		uint16 pipeCount = stackPipeCount;

		for (BleAdapter::Service *service = services; service != nullptr; service = service->next) {
			if (!service->uuid.IsValid()) {
				return ResultStatus::invalidParameter;
			}

			for (BleAdapter::Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (!characteristic->uuid.IsValid()) {
					return ResultStatus::invalidParameter;
				}

				if (characteristic->GetCapacity() > maxValueSize) {
					return ResultStatus::outOfRange;
				}

				if (characteristic->GetLength() > characteristic->GetCapacity()) {
					return ResultStatus::invalidParameter;
				}

				ResultStatus securityStatus = ValidateSecurity(characteristic->readSecurity, characteristic->writeSecurity, options);
				if (securityStatus != ResultStatus::ok) {
					return securityStatus;
				}

				for (BleAdapter::Descriptor *descriptor = characteristic->descriptors; descriptor != nullptr; descriptor = descriptor->next) {
					if (descriptor->uuid.size != 2) {
						return ResultStatus::notSupported;
					}

					// The stack owns the client configuration descriptor, BleAdapter.h:36.
					if (descriptor->uuid == BleAdapter::Uuid(BleAdapter::clientCharacteristicConfigurationUuid)) {
						return ResultStatus::invalidParameter;
					}

					if (descriptor->permissions.write || descriptor->readSecurity != BleAdapter::Security::Open || descriptor->writeSecurity != BleAdapter::Security::Open) {
						return ResultStatus::notSupported;
					}

					if (descriptor->GetCapacity() > maxValueSize || descriptor->GetLength() > maxValueSize) {
						return ResultStatus::outOfRange;
					}
				}

				uint8 pipes = PipeCount(characteristic->properties);
				if (pipes > 0) {
					// A pipe packet carries at most maxPipeTxData bytes (aci.h:68), and the chip has no longer transfer.
					if (characteristic->GetCapacity() > AciProtocol::maxPipeTxData) {
						return ResultStatus::outOfRange;
					}

					pipedCharacteristics++;
					pipeCount += pipes;
				}
			}
		}

		if (pipedCharacteristics > bindingCapacity) {
			return ResultStatus::outOfRange;
		}

		// The stack's pipes count against the chip's limit too.
		if (pipeCount > aciMaxPipes) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	// Sends every message of the setup to sink, in order. sink is called as sink(const AciFrame&) and returns a ResultStatus; the
	// first status that is not ok stops the build and is returned. bindings receives one entry per piped characteristic of the
	// table, in table order, and count is the number of entries. The stack's characteristics have no entries. The caller checks
	// Validate() first.
	template <typename Sink>
	static ResultStatus Build(BleAdapter::Service *services, const Options &options, Binding *bindings, uint8 bindingCapacity, uint8 &count, Sink &&sink) {
		count = 0;
		uint8 pipedCharacteristics = stackPipedCharacteristics;
		uint8 pipeCount = stackPipeCount;
		for (BleAdapter::Service *service = services; service != nullptr; service = service->next) {
			for (BleAdapter::Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				uint8 pipes = PipeCount(characteristic->properties);
				if (pipes > 0) {
					pipedCharacteristics++;
					pipeCount = static_cast<uint8>(pipeCount + pipes);
				}
			}
		}

		Emitter<Sink> emitter{ sink, 0xFFFF };

		ResultStatus status = EmitBaseMessages(emitter, pipedCharacteristics, pipeCount, options);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The stack's attributes first, then the table. Handles, pipes and offsets run on from one part to the next.
		StackAttributes stackAttributes(options);
		uint8 stackCount = 0;
		uint16 offset = 0;
		uint16 handle = 1;
		uint8 pipe = 1;

		status = EmitServices(emitter, &stackAttributes.genericAccessService, stackAttributes.bindings, stackCharacteristicCount, stackCount, pipe, handle, offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EmitServices(emitter, services, bindings, bindingCapacity, count, pipe, handle, offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The closing entry of the attribute block.
		AciFrame terminator;
		terminator.bytes[0] = 4;
		terminator.bytes[AciProtocol::setupMessageHeaderSize] = 0x00;
		status = EmitBlockMessage(emitter, terminator, AciProtocol::setupBlockGatt, offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The local pipes: the stack's, then the table's, in the same order as the attributes.
		uint16 pipeOffset = 0;
		status = EmitPipeBlock(emitter, stackAttributes.bindings, stackCount, pipeOffset);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EmitPipeBlock(emitter, bindings, count, pipeOffset);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The CRC covers every message before it, and the five header bytes of this one, which are set before it is taken.
		AciFrame crcFrame;
		crcFrame.bytes[0] = 6;
		crcFrame.bytes[1] = AciProtocol::cmdSetup;
		crcFrame.bytes[2] = static_cast<uint8>(AciProtocol::setupBlockCrc << 4);
		crcFrame.bytes[3] = 0;
		crcFrame.bytes[AciProtocol::setupMessageHeaderSize] = 3;
		emitter.crc = Crc16(emitter.crc, crcFrame.bytes, 5);
		crcFrame.bytes[5] = HighByte(emitter.crc);
		crcFrame.bytes[6] = LowByte(emitter.crc);
		return sink(crcFrame);
	}


	// The CRC-16/CCITT of the setup: the polynomial 1021h, the start value 0xFFFF, and the data taken byte by byte, most
	// significant bit first. The old driver computes the same value, nRF8001.h:1555 to :1566.
	static uint16 Crc16(uint16 seed, const uint8 *data, uint8 length) {
		uint16 crc = seed;
		for (uint8 index = 0; index < length; index++) {
			uint8 mixed = static_cast<uint8>((crc >> 8) ^ data[index]);
			mixed = static_cast<uint8>(mixed ^ (mixed >> 4));
			crc = static_cast<uint16>((crc << 8) ^ (static_cast<uint16>(mixed) << 12) ^ (static_cast<uint16>(mixed) << 5) ^ mixed);
		}
		return crc;
	}


	// The number of pipes a set of properties takes: one for each of notify, indicate, write without response, write and read.
	static uint8 PipeCount(const BleAdapter::Properties &properties) {
		uint8 count = 0;
		count = static_cast<uint8>(count + (properties.notify ? 1 : 0));
		count = static_cast<uint8>(count + (properties.indicate ? 1 : 0));
		count = static_cast<uint8>(count + (properties.writeWithoutResponse ? 1 : 0));
		count = static_cast<uint8>(count + (properties.write ? 1 : 0));
		count = static_cast<uint8>(count + (properties.read ? 1 : 0));
		return count;
	}


private:
	// The five attributes of the stack as one table: the Generic Access service with the device name and the appearance, and the
	// Generic Attribute service with Service Changed. The values are copied in, and they live with the table for the build. Their
	// bindings hold the pipes of the stack's three characteristics.
	struct StackAttributes {
		uint8 nameStorage[deviceNameCapacity] = {};
		uint8 appearanceStorage[appearanceCapacity] = {};
		uint8 servicesChangedStorage[servicesChangedCapacity] = {};

		BleAdapter::Characteristic deviceName;
		BleAdapter::Characteristic appearance;
		BleAdapter::Characteristic servicesChanged;
		BleAdapter::Service genericAccessService;
		BleAdapter::Service genericAttributeService;
		Binding bindings[stackCharacteristicCount];

		explicit StackAttributes(const Options &options)
			: deviceName(BleAdapter::Uuid(typeDeviceName), ReadOnly(), nameStorage, deviceNameCapacity),
			appearance(BleAdapter::Uuid(typeAppearance), ReadOnly(), appearanceStorage, appearanceCapacity),
			servicesChanged(BleAdapter::Uuid(typeServicesChanged), IndicateOnly(), servicesChangedStorage, servicesChangedCapacity),
			genericAccessService(BleAdapter::Uuid(typeGenericAccessService)),
			genericAttributeService(BleAdapter::Uuid(typeGenericAttributeService)) {
			uint8 length = options.nameLength > deviceNameCapacity ? deviceNameCapacity : options.nameLength;
			if (length > 0) {
				std::memcpy(nameStorage, options.name, length);
			}
			deviceName.SetLength(length);

			appearanceStorage[0] = LowByte(options.appearance);
			appearanceStorage[1] = HighByte(options.appearance);
			appearance.SetLength(appearanceCapacity);

			genericAccessService.AddCharacteristic(deviceName);
			genericAccessService.AddCharacteristic(appearance);
			genericAccessService.next = &genericAttributeService;
			genericAttributeService.AddCharacteristic(servicesChanged);
		}
	};


	static uint8 HighByte(uint16 value) {
		return static_cast<uint8>(value >> 8);
	}


	static uint8 LowByte(uint16 value) {
		return static_cast<uint8>(value & 0xFF);
	}


	// The UUID in the order it is sent: least significant byte first, which is how the old driver copies it (nRF8001.h:346,
	// :422). The UUID bytes are stored most significant first, BleAdapter.h:39.
	static uint8 WriteUuidLittleEndian(const BleAdapter::Uuid &uuid, uint8 *destination) {
		for (uint8 index = 0; index < uuid.size; index++) {
			destination[index] = uuid.bytes[uuid.size - 1 - index];
		}
		return uuid.size;
	}


	// A 16-bit UUID in the most significant byte first order the type fields use (nRF8001.h:341, :472). A 128-bit UUID gives zeros.
	static void WriteShortUuidBigEndian(const BleAdapter::Uuid &uuid, uint8 *destination) {
		if (uuid.size == 2) {
			destination[0] = uuid.bytes[0];
			destination[1] = uuid.bytes[1];
		} else {
			destination[0] = 0;
			destination[1] = 0;
		}
	}


	// The properties of a value the peer reads and the application does not write from the link.
	static BleAdapter::Properties ReadOnly() {
		BleAdapter::Properties properties;
		properties.read = true;
		return properties;
	}


	// The properties of Service Changed, which only indicates.
	static BleAdapter::Properties IndicateOnly() {
		BleAdapter::Properties properties;
		properties.indicate = true;
		return properties;
	}


	static uint8 PipeFlags(const Binding &binding) {
		uint8 flags = 0;
		if (binding.notifyPipe != 0) {
			flags = static_cast<uint8>(flags | 0x02);
		}
		if (binding.indicatePipe != 0) {
			flags = static_cast<uint8>(flags | 0x04);
		}
		if (binding.writeWithoutResponsePipe != 0) {
			flags = static_cast<uint8>(flags | 0x08);
		}
		if (binding.writePipe != 0) {
			flags = static_cast<uint8>(flags | 0x10);
		}
		if (binding.readPipe != 0) {
			flags = static_cast<uint8>(flags | 0x80);
		}
		return flags;
	}


	// The pipes of one characteristic, in the order the old driver numbers them (nRF8001.h:363 to :396).
	static void AssignPipes(Binding &binding, uint8 &pipe) {
		const BleAdapter::Properties &properties = binding.characteristic->properties;
		if (properties.notify) {
			binding.notifyPipe = pipe++;
		}
		if (properties.indicate) {
			binding.indicatePipe = pipe++;
		}
		if (properties.writeWithoutResponse) {
			binding.writeWithoutResponsePipe = pipe++;
		}
		if (properties.write) {
			binding.writePipe = pipe++;
		}
		if (properties.read) {
			binding.readPipe = pipe++;
		}
	}


	static ResultStatus ValidateSecurity(BleAdapter::Security readSecurity, BleAdapter::Security writeSecurity, const Options &options) {
		if (readSecurity == BleAdapter::Security::Authenticated || writeSecurity == BleAdapter::Security::Authenticated) {
			return ResultStatus::notSupported;
		}

		if ((readSecurity == BleAdapter::Security::Encrypted || writeSecurity == BleAdapter::Security::Encrypted) && !options.bonding) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// Sends one message: sets the opcode, the block type with the high nibble of the offset, and the low byte of the offset,
	// then advances the offset by the data the message carries (nRF8001.h:1511 to :1521).
	template <typename Sink>
	static ResultStatus EmitBlockMessage(Emitter<Sink> &emitter, AciFrame &frame, uint8 blockType, uint16 &offset) {
		frame.bytes[1] = AciProtocol::cmdSetup;
		frame.bytes[2] = static_cast<uint8>((blockType << 4) | ((offset >> 8) & 0x0F));
		frame.bytes[3] = LowByte(offset);
		return Send(emitter, frame, offset);
	}


	// Sends a message as it is, with the CRC of its bytes added to the running value, and advances the offset.
	template <typename Sink>
	static ResultStatus Send(Emitter<Sink> &emitter, const AciFrame &frame, uint16 &offset) {
		emitter.crc = Crc16(emitter.crc, frame.bytes, static_cast<uint8>(frame.bytes[0] + 1));
		ResultStatus status = emitter.sink(frame);
		if (status != ResultStatus::ok) {
			return status;
		}

		offset = static_cast<uint16>(offset + frame.bytes[0] - 3);
		return ResultStatus::ok;
	}


	template <typename Sink>
	static ResultStatus EmitBaseMessages(Emitter<Sink> &emitter, uint8 pipedCharacteristics, uint8 pipeCount, const Options &options) {
		AciFrame frames[7];
		for (uint8 row = 0; row < 7; row++) {
			for (uint8 column = 0; column < AciProtocol::maxFrameSize; column++) {
				frames[row].bytes[column] = baseMessages[row][column];
			}
		}

		// Counts of the connection: no remote services, the local piped characteristics and their pipes, no remote pipes.
		frames[1].bytes[10] = pipedCharacteristics;
		frames[1].bytes[12] = pipeCount;
		if (options.bonding) {
			frames[1].bytes[8] = static_cast<uint8>(frames[1].bytes[8] | 0x02);
			frames[4].bytes[4] = static_cast<uint8>(frames[4].bytes[4] | 0x01);
		}

		// The name goes into the scan response, which needs the flags of the scan data in the block of the base message 3.
		if (options.nameLength > 0) {
			frames[3].bytes[12] = static_cast<uint8>(frames[3].bytes[12] | 0x40);
			frames[3].bytes[16] = static_cast<uint8>(frames[3].bytes[16] | 0x40);
			frames[3].bytes[24] = static_cast<uint8>(frames[3].bytes[24] | 0x40);

			uint8 length = options.nameLength > maxNameRecord ? maxNameRecord : options.nameLength;
			frames[6].bytes[4] = options.nameLength > maxNameRecord ? 0x08 : 0x09;
			frames[6].bytes[5] = length;
			std::memcpy(&frames[6].bytes[6], options.name, length);
		}

		// The advertising element of a service UUID, as the old driver's begin() writes it (nRF8001.h:280 to :305 at d693b65).
		// Base message 2 gets the flags of the advertising data (data[18] and data[22], which are bytes 22 and 26 of the message)
		// and data[26], the count of custom UUIDs, which counts the remote attributes only (nRF8001.h:199 to :208), so it is zero.
		// Base message 3 gets its flag (data[16], byte 20). Base message 5 gets the type and the length of the element in data[0]
		// and data[1], and the UUID, least significant byte first, after them. Its length byte, 25, covers the element.
		if (options.advertisingServiceUuid.size != 0) {
			frames[2].bytes[22] = static_cast<uint8>(frames[2].bytes[22] | 0x40);
			frames[2].bytes[26] = static_cast<uint8>(frames[2].bytes[26] | 0x40);
			frames[2].bytes[30] = 0;

			frames[3].bytes[20] = static_cast<uint8>(frames[3].bytes[20] | 0x40);

			frames[5].bytes[4] = options.advertisingServiceUuid.size == 2 ? 0x02 : 0x06;
			frames[5].bytes[5] = options.advertisingServiceUuid.size;
			WriteUuidLittleEndian(options.advertisingServiceUuid, &frames[5].bytes[6]);
		}

		uint16 offset = 0;
		for (uint8 row = 0; row < 7; row++) {
			ResultStatus status = Send(emitter, frames[row], offset);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Emits the services of a chain in order, each with its characteristics. Every characteristic gets a binding in bindings, which
	// keeps its handles and pipes for the pipe block; count is the number of bindings written.
	template <typename Sink>
	static ResultStatus EmitServices(Emitter<Sink> &emitter, BleAdapter::Service *services, Binding *bindings, uint8 bindingCapacity, uint8 &count, uint8 &pipe, uint16 &handle, uint16 &offset) {
		for (BleAdapter::Service *service = services; service != nullptr; service = service->next) {
			ResultStatus status = EmitService(emitter, *service, handle, offset);
			if (status != ResultStatus::ok) {
				return status;
			}

			for (BleAdapter::Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (count >= bindingCapacity) {
					return ResultStatus::outOfRange;
				}

				Binding &binding = bindings[count];
				binding = Binding{};
				binding.characteristic = characteristic;
				AssignPipes(binding, pipe);

				status = EmitCharacteristic(emitter, *characteristic, binding, handle, offset);
				if (status != ResultStatus::ok) {
					return status;
				}

				count++;
			}
		}

		return ResultStatus::ok;
	}


	template <typename Sink>
	static ResultStatus EmitService(Emitter<Sink> &emitter, BleAdapter::Service &service, uint16 &handle, uint16 &offset) {
		uint8 uuidLength = service.uuid.size;
		AciFrame frame;
		frame.bytes[0] = static_cast<uint8>(12 + uuidLength);
		uint8 *data = &frame.bytes[AciProtocol::setupMessageHeaderSize];
		data[0] = 0x04;
		data[1] = 0x04;
		data[2] = uuidLength;
		data[3] = uuidLength;
		data[4] = HighByte(handle);
		data[5] = LowByte(handle);
		data[6] = HighByte(typeService);
		data[7] = LowByte(typeService);
		data[8] = 0x01;
		WriteUuidLittleEndian(service.uuid, &data[9]);
		handle++;
		return EmitBlockMessage(emitter, frame, AciProtocol::setupBlockGatt, offset);
	}


	template <typename Sink>
	static ResultStatus EmitCharacteristic(Emitter<Sink> &emitter, BleAdapter::Characteristic &characteristic, Binding &binding, uint16 &handle, uint16 &offset) {
		const BleAdapter::Properties &properties = characteristic.properties;
		uint8 uuidLength = characteristic.uuid.size;

		// The declaration, with the handle of the value it introduces (nRF8001.h:400 to :420). The value handle is stored low byte
		// first at data[10] and data[11], as the old driver writes it.
		uint16 declarationHandle = handle;
		handle++;
		binding.valueHandle = handle;
		handle++;

		AciFrame declaration;
		declaration.bytes[0] = static_cast<uint8>(15 + uuidLength);
		uint8 *data = &declaration.bytes[AciProtocol::setupMessageHeaderSize];
		data[0] = 0x04;
		data[1] = 0x04;
		data[2] = static_cast<uint8>(3 + uuidLength);
		data[3] = static_cast<uint8>(3 + uuidLength);
		data[4] = HighByte(declarationHandle);
		data[5] = LowByte(declarationHandle);
		data[6] = HighByte(typeCharacteristic);
		data[7] = LowByte(typeCharacteristic);
		data[8] = 0x01;
		data[9] = PropertyByte(properties);
		data[10] = LowByte(binding.valueHandle);
		data[11] = HighByte(binding.valueHandle);
		WriteUuidLittleEndian(characteristic.uuid, &data[12]);
		ResultStatus status = EmitBlockMessage(emitter, declaration, AciProtocol::setupBlockGatt, offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EmitValueDeclaration(emitter, characteristic, binding, offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EmitValue(emitter, characteristic.GetValue(), characteristic.GetLength(), characteristic.GetCapacity(), offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (properties.notify || properties.indicate) {
			binding.configHandle = handle;
			AciFrame configuration;
			configuration.bytes[0] = 14;
			uint8 *configurationData = &configuration.bytes[AciProtocol::setupMessageHeaderSize];
			configurationData[0] = 0x46;
			configurationData[1] = 0x14;
			configurationData[2] = 0x03;
			configurationData[3] = 0x02;
			configurationData[4] = HighByte(handle);
			configurationData[5] = LowByte(handle);
			configurationData[6] = HighByte(typeClientCharacteristicConfiguration);
			configurationData[7] = LowByte(typeClientCharacteristicConfiguration);
			configurationData[8] = 0x01;
			handle++;
			status = EmitBlockMessage(emitter, configuration, AciProtocol::setupBlockGatt, offset);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		for (BleAdapter::Descriptor *descriptor = characteristic.descriptors; descriptor != nullptr; descriptor = descriptor->next) {
			status = EmitDescriptor(emitter, *descriptor, handle, offset);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	static uint8 PropertyByte(const BleAdapter::Properties &properties) {
		uint8 value = 0;
		if (properties.read) {
			value = static_cast<uint8>(value | propertyRead);
		}
		if (properties.writeWithoutResponse) {
			value = static_cast<uint8>(value | propertyWriteWithoutResponse);
		}
		if (properties.write) {
			value = static_cast<uint8>(value | propertyWrite);
		}
		if (properties.notify) {
			value = static_cast<uint8>(value | propertyNotify);
		}
		if (properties.indicate) {
			value = static_cast<uint8>(value | propertyIndicate);
		}
		return value;
	}


	// The value declaration: the access bits of the value (nRF8001.h:459 to :482). Security sets the bit the old driver sets
	// for a bonded table (nRF8001.h:439 to :444).
	template <typename Sink>
	static ResultStatus EmitValueDeclaration(Emitter<Sink> &emitter, const BleAdapter::Characteristic &characteristic, const Binding &binding, uint16 &offset) {
		const BleAdapter::Properties &properties = characteristic.properties;
		AciFrame frame;
		frame.bytes[0] = 12;
		uint8 *data = &frame.bytes[AciProtocol::setupMessageHeaderSize];
		data[0] = 0x04;
		data[1] = 0x00;
		if (properties.writeWithoutResponse || properties.write) {
			data[0] = static_cast<uint8>(data[0] | 0x40);
			data[1] = static_cast<uint8>(data[1] | 0x10);
		}
		if (properties.notify) {
			data[0] = static_cast<uint8>(data[0] | 0x10);
		}
		if (properties.indicate) {
			data[0] = static_cast<uint8>(data[0] | 0x20);
		}
		if (properties.read) {
			data[1] = static_cast<uint8>(data[1] | 0x04);
		}
		if (characteristic.readSecurity != BleAdapter::Security::Open || characteristic.writeSecurity != BleAdapter::Security::Open) {
			data[1] = static_cast<uint8>(data[1] | 0x08);
		}
		data[2] = static_cast<uint8>(characteristic.GetCapacity());
		data[3] = static_cast<uint8>(characteristic.GetLength());
		data[4] = HighByte(binding.valueHandle);
		data[5] = LowByte(binding.valueHandle);
		WriteShortUuidBigEndian(characteristic.uuid, &data[6]);
		data[8] = 0x01;
		return EmitBlockMessage(emitter, frame, AciProtocol::setupBlockGatt, offset);
	}


	// The value bytes in messages of up to 28 bytes. Bytes past the length are zeros (nRF8001.h:484 to :503). A constant value
	// has no room past its length, so its capacity is its length.
	template <typename Sink>
	static ResultStatus EmitValue(Emitter<Sink> &emitter, const uint8 *value, uint16 length, uint16 capacity, uint16 &offset) {
		uint16 position = 0;
		while (position < capacity) {
			uint16 chunk = static_cast<uint16>(capacity - position);
			if (chunk > AciProtocol::setupMaxData) {
				chunk = AciProtocol::setupMaxData;
			}

			AciFrame frame;
			frame.bytes[0] = static_cast<uint8>(3 + chunk);
			for (uint16 index = 0; index < chunk; index++) {
				bool present = (position + index) < length;
				frame.bytes[AciProtocol::setupMessageHeaderSize + index] = present ? value[position + index] : 0;
			}

			ResultStatus status = EmitBlockMessage(emitter, frame, AciProtocol::setupBlockGatt, offset);
			if (status != ResultStatus::ok) {
				return status;
			}

			position = static_cast<uint16>(position + chunk);
		}
		return ResultStatus::ok;
	}


	template <typename Sink>
	static ResultStatus EmitDescriptor(Emitter<Sink> &emitter, BleAdapter::Descriptor &descriptor, uint16 &handle, uint16 &offset) {
		AciFrame frame;
		frame.bytes[0] = 12;
		uint8 *data = &frame.bytes[AciProtocol::setupMessageHeaderSize];
		data[0] = 0x04;
		data[1] = 0x04;
		data[2] = static_cast<uint8>(descriptor.GetLength());
		data[3] = static_cast<uint8>(descriptor.GetLength());
		data[4] = HighByte(handle);
		data[5] = LowByte(handle);
		WriteShortUuidBigEndian(descriptor.uuid, &data[6]);
		data[8] = 0x01;
		handle++;
		ResultStatus status = EmitBlockMessage(emitter, frame, AciProtocol::setupBlockGatt, offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		return EmitValue(emitter, descriptor.GetValue(), descriptor.GetLength(), descriptor.GetLength(), offset);
	}


	// The local pipes of the bindings, one message for each piped characteristic (nRF8001.h:665 to :715). The offset carries on
	// from one call to the next, so the stack's pipes and the table's share one block.
	template <typename Sink>
	static ResultStatus EmitPipeBlock(Emitter<Sink> &emitter, const Binding *bindings, uint8 count, uint16 &pipeOffset) {
		for (uint8 index = 0; index < count; index++) {
			const Binding &binding = bindings[index];
			if (PipeCount(binding.characteristic->properties) == 0) {
				continue;
			}

			AciFrame pipeFrame;
			pipeFrame.bytes[0] = 13;
			uint8 *data = &pipeFrame.bytes[AciProtocol::setupMessageHeaderSize];
			data[2] = 0x01;
			data[5] = 0x04;
			data[6] = HighByte(binding.valueHandle);
			data[7] = LowByte(binding.valueHandle);
			data[8] = HighByte(binding.configHandle);
			data[9] = LowByte(binding.configHandle);
			data[4] = PipeFlags(binding);

			ResultStatus status = EmitBlockMessage(emitter, pipeFrame, AciProtocol::setupBlockPipe, pipeOffset);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}
};
