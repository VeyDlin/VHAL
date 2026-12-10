#pragma once
#include "IAdapter.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Data/ByteConverter.h>
#include <cstring>
#include <span>
#include <type_traits>

#define VHAL_BLE_ADAPTER


// Bluetooth Low Energy: the peripheral role (advertising and a GATT server) and the observer role (scanning).
// Central connections and a GATT client are not part of this version.
//
// The class is not a template: a chip's built-in radio and an external BLE driver both implement it, and portable
// code takes a BLEAdapter& without knowing which one it got. All BLE types are nested here, so they do not clash
// with the names of other drivers.
//
// The GATT table is declared up front. The application creates the Service and Characteristic objects, registers them
// with AddService() before SetParameters() starts the radio, and keeps them alive while the radio runs. Once the
// radio is started the table is fixed and AddService() returns busy.
//
// Callbacks run in the context of the BLE host task, not the caller's. Do not block in them.
class BLEAdapter : public IAdapter {
public:
	using ConnectionHandle = uint16;
	static constexpr ConnectionHandle invalidConnection = 0xFFFF;

	// The legacy advertising PDU carries at most 31 bytes of advertising data and 31 bytes of scan response data.
	static constexpr uint8 maxLegacyDataSize = 31;

	// Client Characteristic Configuration (0x2902). The stack owns it: notify and indicate add it to a characteristic, so a
	// table that holds it is refused.
	static constexpr uint16 clientCharacteristicConfigurationUuid = 0x2902;


	// bytes holds the UUID in the order it is written: bytes[0] is the most significant byte.
	struct Uuid {
		static constexpr uint8 maxSize = 16;

		uint8 bytes[maxSize] = {};
		uint8 size = 0;						// 2 or 16. 0 is an empty UUID.

		constexpr Uuid() { }

		constexpr Uuid(uint16 shortUuid) {
			ByteConverter::Put<uint16, ByteOrder::big>(bytes, 0, shortUuid);
			size = 2;
		}


		// Accepts 32 hex digits, dashes anywhere are ignored and letter case does not matter.
		// Anything else gives an empty UUID.
		static constexpr Uuid FromString(const char *text) {
			Uuid result;
			if (text == nullptr) {
				return result;
			}

			uint8 digits = 0;
			for (uint16 i = 0; text[i] != '\0'; i++) {
				if (text[i] == '-') {
					continue;
				}

				int8 value = HexValue(text[i]);
				if (value < 0 || digits == maxSize * 2) {
					return Uuid();
				}

				uint8 index = digits / 2;
				if ((digits % 2) == 0) {
					result.bytes[index] = static_cast<uint8>(value << 4);
				} else {
					result.bytes[index] = static_cast<uint8>(result.bytes[index] | value);
				}

				digits++;
			}

			if (digits != maxSize * 2) {
				return Uuid();
			}

			result.size = maxSize;
			return result;
		}


		constexpr bool IsValid() const {
			return size == 2 || size == maxSize;
		}


		constexpr bool operator==(const Uuid& other) const noexcept {
			if (size != other.size) {
				return false;
			}

			for (uint8 i = 0; i < maxSize; i++) {
				if (bytes[i] != other.bytes[i]) {
					return false;
				}
			}
			return true;
		}


		constexpr bool operator!=(const Uuid& other) const noexcept {
			return !(*this == other);
		}


	private:
		static constexpr int8 HexValue(char digit) {
			if (digit >= '0' && digit <= '9') {
				return static_cast<int8>(digit - '0');
			}

			if (digit >= 'a' && digit <= 'f') {
				return static_cast<int8>(digit - 'a' + 10);
			}

			if (digit >= 'A' && digit <= 'F') {
				return static_cast<int8>(digit - 'A' + 10);
			}

			return -1;
		}
	};


	enum class AddressType { Public, Random };


	// address.bytes[0] is the first octet as printed.
	struct Address {
		MacAddress address;
		AddressType type = AddressType::Public;
	};


	struct Properties {
		bool read = false;
		bool write = false;
		bool writeWithoutResponse = false;
		bool notify = false;
		bool indicate = false;
	};


	// Access requirement of a characteristic. Encrypted needs a bonded or paired link; Authenticated also needs a
	// pairing that was protected against a man in the middle.
	enum class Security { Open, Encrypted, Authenticated };


	// The bytes of a characteristic or a descriptor. They are either the caller's buffer, which the application and remote
	// writes change, or a read-only value in flash, which nothing changes.
	class AttributeValue {
	protected:
		const uint8 *valueBytes = nullptr;		// what a read sends: the buffer, or the flash value
		uint8 *buffer = nullptr;				// nullptr for a constant value, which has no storage
		uint16 capacity = 0;
		uint16 length = 0;
		bool constant = false;


	public:
		ResultStatus SetValue(const uint8 *data, uint16 size) {
			if (constant) {
				return ResultStatus::notSupported;
			}

			if (size > capacity) {
				return ResultStatus::outOfRange;
			}

			if (size > 0) {
				if (data == nullptr) {
					return ResultStatus::invalidParameter;
				}

				std::memcpy(buffer, data, size);
			}

			length = size;
			return ResultStatus::ok;
		}


		template<typename T>
		ResultStatus Set(const T& value) {
			static_assert(std::is_trivially_copyable<T>::value, "BLEAdapter: a characteristic value must be trivially copyable");
			return SetValue(reinterpret_cast<const uint8 *>(&value), sizeof(T));
		}


		const uint8 *GetValue() const {
			return valueBytes;
		}


		uint16 GetLength() const {
			return length;
		}


		uint16 GetCapacity() const {
			return capacity;
		}


		// invalidData when the stored length is not sizeof(T).
		template<typename T>
		Result<T> Get() const {
			static_assert(std::is_trivially_copyable<T>::value, "BLEAdapter: a characteristic value must be trivially copyable");
			if (length != sizeof(T)) {
				return ResultStatus::invalidData;
			}

			T value = {};
			std::memcpy(&value, valueBytes, sizeof(T));
			return value;
		}


		// For ports: the GATT access callback writes a remote write straight into the storage, then records its length.
		// nullptr for a constant value.
		uint8 *GetStorage() {
			return buffer;
		}


		void SetLength(uint16 val) {
			length = val;
		}


		bool IsConstant() const {
			return constant;
		}


	protected:
		// The value lives in the caller's buffer, which must outlive the object.
		AttributeValue(uint8 *buffer, uint16 capacity) : valueBytes(buffer), buffer(buffer), capacity(capacity) { }


		// A read-only value in flash, which must outlive the object. Its length is its size from the start.
		AttributeValue(const uint8 *bytes, uint16 size) : valueBytes(bytes), capacity(size), length(size), constant(true) { }
	};


	// A descriptor of a characteristic, such as the user description (0x2901). The stack owns the Client Characteristic
	// Configuration descriptor (0x2902), so a table that holds one is refused.
	class Descriptor : public AttributeValue {
	public:
		struct Permissions {
			bool read = false;
			bool write = false;
		};


		Uuid uuid;
		Permissions permissions;
		Security readSecurity = Security::Open;
		Security writeSecurity = Security::Open;

		// Runs before the value is sent, like Characteristic::onRead.
		Callback::Function<void(ConnectionHandle connection)> onRead;

		// Runs after the new value is stored, like Characteristic::onWrite.
		Callback::Function<void(ConnectionHandle connection)> onWrite;

		// For ports: the next descriptor of the same characteristic.
		Descriptor *next = nullptr;


		// The value lives in the caller's buffer, which must outlive the descriptor.
		Descriptor(Uuid uuid, Permissions permissions, uint8 *buffer, uint16 capacity)
			: AttributeValue(buffer, capacity), uuid(uuid), permissions(permissions) { }


		// A read-only value in flash. A permission to write it is refused by the port.
		Descriptor(Uuid uuid, Permissions permissions, const uint8 *bytes, uint16 size)
			: AttributeValue(bytes, size), uuid(uuid), permissions(permissions) { }
	};


	class Characteristic : public AttributeValue {
	public:
		Uuid uuid;
		Properties properties;
		Security readSecurity = Security::Open;
		Security writeSecurity = Security::Open;

		// Runs before the value is sent, so the application can refresh the value with Set().
		Callback::Function<void(ConnectionHandle connection)> onRead;

		// Runs after the new value is stored.
		Callback::Function<void(ConnectionHandle connection)> onWrite;

		Callback::Function<void(ConnectionHandle connection, bool notify, bool indicate)> onSubscribe;


		// For ports: the handle the stack assigned to the value, the next characteristic of the service, and the first
		// descriptor of this characteristic.
		uint16 valueHandle = 0;
		Characteristic *next = nullptr;
		Descriptor *descriptors = nullptr;


		// The value lives in the caller's buffer, which must outlive the characteristic.
		// Reads and writes of the value are not locked: the application must not call SetValue() or Set() while a
		// remote write to the same characteristic can be in progress, unless it synchronises the two itself.
		Characteristic(Uuid uuid, Properties properties, uint8 *buffer, uint16 capacity)
			: AttributeValue(buffer, capacity), uuid(uuid), properties(properties) { }


		// A read-only value in flash, such as a const array. It has no writable storage: a port refuses the write and
		// writeWithoutResponse properties for it, and SetValue() and Set() return notSupported.
		Characteristic(Uuid uuid, Properties properties, const uint8 *value, uint16 size)
			: AttributeValue(value, size), uuid(uuid), properties(properties) { }


		// A characteristic can hold several descriptors. Adding one that is already in the list does nothing.
		void AddDescriptor(Descriptor& descriptor) {
			Descriptor **link = &descriptors;
			while (*link != nullptr) {
				if (*link == &descriptor) {
					return;
				}

				link = &(*link)->next;
			}

			descriptor.next = nullptr;
			*link = &descriptor;
		}
	};


	template<uint16 Capacity>
	class CharacteristicStatic : public Characteristic {
	protected:
		uint8 storage[Capacity] = {};


	public:
		CharacteristicStatic(Uuid uuid, Properties properties) : Characteristic(uuid, properties, storage, Capacity) { }
	};


	class Service {
	public:
		Uuid uuid;
		Characteristic *characteristics = nullptr;
		Service *next = nullptr;


	public:
		explicit Service(Uuid uuid) : uuid(uuid) { }


		// A characteristic belongs to one service. Adding one that is already in the list does nothing.
		void AddCharacteristic(Characteristic& characteristic) {
			Characteristic **link = &characteristics;
			while (*link != nullptr) {
				if (*link == &characteristic) {
					return;
				}

				link = &(*link)->next;
			}

			characteristic.next = nullptr;
			*link = &characteristic;
		}
	};


	enum class Event { Connected, Disconnected, AdvertisingStopped, ScanStopped, MtuChanged, SecurityChanged };


	enum class IoCapability { None, DisplayOnly, KeyboardOnly, DisplayYesNo, KeyboardDisplay };


	struct Parameters {
		const char *deviceName = "VHAL";
		uint16 appearance = 0;
		bool bonding = false;
		bool secureConnections = true;
		bool mitm = false;
		IoCapability ioCapability = IoCapability::None;
	};


	struct AdvertisingConfig {
		bool connectable = true;
		uint16 intervalMinMs = 100;
		uint16 intervalMaxMs = 150;
		uint32 durationMs = 0;					// 0 advertises until stopped
		bool includeName = true;
		const Uuid *serviceUuids = nullptr;
		uint8 serviceUuidCount = 0;
		const uint8 *manufacturerData = nullptr;
		uint8 manufacturerDataSize = 0;

		// Raw advertising data, sent as given. It holds at most maxLegacyDataSize bytes. When it is not empty, includeName,
		// serviceUuids and manufacturerData are ignored, because the caller has built the whole structure.
		std::span<const uint8> advertisingData;

		// Raw scan response data, sent as given, at most maxLegacyDataSize bytes. Empty sends no scan response. When it is not
		// empty, it replaces the response the port builds from the name.
		std::span<const uint8> scanResponseData;
	};


	struct ScanConfig {
		bool active = false;
		uint16 intervalMs = 100;
		uint16 windowMs = 50;
		uint32 durationMs = 0;					// 0 scans until stopped
		bool filterDuplicates = true;
	};


	// data is valid only during the callback.
	struct ScanResult {
		Address address;
		int8 rssi = 0;
		const uint8 *data = nullptr;
		uint8 dataSize = 0;
		bool connectable = false;
		bool scanResponse = false;
	};


	static constexpr uint8 fieldCompleteName = 0x09;
	static constexpr uint8 fieldShortName = 0x08;
	static constexpr uint8 fieldManufacturerData = 0xFF;

	// Runs in the BLE host task. Do not block in it.
	Callback::Function<void(Event event, ConnectionHandle connection)> onEvent;

	// Called when the stack generated a passkey that the device must show to the peer.
	Callback::Function<void(ConnectionHandle connection, uint32 passkey)> onPasskeyDisplay;


protected:
	Parameters parameters;
	Service *services = nullptr;
	bool started = false;


public:
	// Walks the length, type and value structures of advertising data and returns the first field of the given type.
	// Portable, so an application can read the device name on any port.
	static bool FindAdvertisingField(const uint8 *data, uint8 dataSize, uint8 type, const uint8 *&field, uint8 &fieldSize) {
		uint16 offset = 0;
		while (offset < dataSize) {
			uint8 length = data[offset];

			// A zero length is the padding at the end of the data.
			if (length == 0) {
				return false;
			}

			if (offset + 1 + length > dataSize) {
				return false;
			}

			if (data[offset + 1] == type) {
				field = &data[offset + 2];
				fieldSize = length - 1;
				return true;
			}

			offset = static_cast<uint16>(offset + length + 1);
		}

		return false;
	}


	// Appends the service to the table. Adding one that is already registered does nothing. Only the started radio refuses:
	// the table is memory only, so a service can be added after Deinitialization() and is served by the next start.
	virtual ResultStatus AddService(Service& service) {
		if (started) {
			return ResultStatus::busy;
		}

		Service **link = &services;
		while (*link != nullptr) {
			if (*link == &service) {
				return ResultStatus::ok;
			}

			link = &(*link)->next;
		}

		service.next = nullptr;
		*link = &service;
		return ResultStatus::ok;
	}


	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	const Parameters& GetParameters() const {
		return parameters;
	}


	inline bool IsStarted() const {
		return started;
	}


	// Turns the radio off.
	virtual ResultStatus Stop() = 0;

	virtual ResultStatus StartAdvertising(const AdvertisingConfig& config) = 0;
	virtual ResultStatus StopAdvertising() = 0;

	// Sends the current value to every connection that subscribed, as a notification or an indication according to
	// what that peer subscribed to.
	virtual ResultStatus Notify(Characteristic& characteristic) = 0;

	virtual ResultStatus Disconnect(ConnectionHandle connection) = 0;
	virtual Result<int8> GetRssi(ConnectionHandle connection) = 0;						// dBm
	virtual Result<uint16> GetMtu(ConnectionHandle connection) = 0;
	virtual Result<Address> GetAddress() = 0;											// own address
	virtual Result<Address> GetPeerAddress(ConnectionHandle connection) = 0;

	// Calls onResult for every advertising report until the scan stops.
	virtual ResultStatus StartScan(const ScanConfig& config, Callback::Function<void(const ScanResult& result)> onResult) = 0;
	virtual ResultStatus StopScan() = 0;

	virtual ResultStatus SetTxPower(int8 dBm) = 0;

	// Drives radios that have no task of their own (external chips polled by the application).
	// Ports with their own task leave it empty; calling it is always safe.
	virtual void Process() { }


protected:
	virtual ResultStatus Initialization() = 0;


	inline void CallEvent(Event event, ConnectionHandle connection) {
		if (onEvent != nullptr) {
			onEvent(event, connection);
		}
	}
};
