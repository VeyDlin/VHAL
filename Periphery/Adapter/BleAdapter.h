#pragma once
#include "IAdapter.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/TextNumber/Digits.h>
#include <cstring>
#include <span>
#include <type_traits>

#define VHAL_BLE_ADAPTER


// Bluetooth Low Energy: the peripheral role (advertising and a GATT server), the observer role (scanning), the central role
// (connecting to a peer) and a GATT client over a central connection. The central role and the client are optional: a port
// that does not have them returns notSupported from their methods, which are virtual with that default.
//
// The class is not a template: a chip's built-in radio and an external BLE driver both implement it, and portable
// code takes a BleAdapter& without knowing which one it got. All BLE types are nested here, so they do not clash
// with the names of other drivers.
//
// The GATT table is declared up front. The application creates the Service and Characteristic objects, registers them
// with AddService() before SetParameters() starts the radio, and keeps them alive while the radio runs. Once the
// radio is started the table is fixed and AddService() returns busy.
//
// Callbacks run in the context of the BLE host task, not the caller's. Do not block in them.
class BleAdapter : public IAdapter {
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


		// A text literal: 32 hex digits for a 128-bit UUID, or exactly 4 for a 16-bit one. Dashes are ignored anywhere and letter
		// case does not matter. A text of another form is a compile error, so the constructor takes only a literal. A text that is
		// known only at run time goes through FromString(), which gives an empty UUID instead.
		template<std::size_t Size>
		consteval Uuid(const char (&text)[Size]) {
			int digits = ReadDigits(text, Size - 1, bytes);
			Require<"BLE: a UUID text holds a character that is neither a hex digit nor a dash">(digits >= 0);
			Require<"BLE: a UUID text has 32 hex digits, or 4 for a 16-bit UUID">(digits == maxSize * 2 || digits == 4);
			size = digits == maxSize * 2 ? maxSize : 2;
		}


		// Accepts 32 hex digits, dashes anywhere are ignored and letter case does not matter.
		// Anything else gives an empty UUID.
		static constexpr Uuid FromString(const char *text) {
			Uuid result;
			if (text == nullptr) {
				return result;
			}

			std::size_t length = 0;
			while (text[length] != '\0') {
				length++;
			}

			if (ReadDigits(text, length, result.bytes) != maxSize * 2) {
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
		// Reads the hex digits of text into target, two to a byte with the first digit high. Dashes are skipped. Returns the number
		// of digits, or -1 at a character that is neither a dash nor a hex digit. Digits past the 32nd are counted and not stored.
		static constexpr int ReadDigits(const char *text, std::size_t length, uint8 (&target)[maxSize]) {
			int digits = 0;
			for (std::size_t i = 0; i < length; i++) {
				if (text[i] == '-') {
					continue;
				}

				int value = DigitValue(text[i], 16);
				if (value < 0) {
					return -1;
				}

				if (digits < maxSize * 2) {
					uint8 index = static_cast<uint8>(digits / 2);
					if ((digits % 2) == 0) {
						target[index] = static_cast<uint8>(value << 4);
					} else {
						target[index] = static_cast<uint8>(target[index] | value);
					}
				}

				digits++;
			}

			return digits;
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
	// pairing that was protected against a man in the middle. readSecurity guards everything that sends the value: a read, and
	// the subscription to notifications and indications. writeSecurity guards the writes of the value.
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

		// Runs with the new flags when a peer changes its subscription, when a bonded peer comes back with one, and with false for both when the
		// connection of a subscribed peer ends.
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


	// SecurityChanged is raised when a pairing or an encryption has succeeded, and GetSecurity() then gives the level of the link. An attempt
	// that failed raises PairingFailed, and the link stays as it was.
	enum class Event {
		Connected,
		Disconnected,
		AdvertisingStopped,
		ScanStopped,
		MtuChanged,
		SecurityChanged,
		ConnectFailed,
		ConnectCancelled,
		PairingFailed
	};


	// A node that the caller owns and links into the adapter with AddEventListener(). A listener receives every event after
	// onEvent has run, so a service and a client can both see the same events. The node is intrusive: no heap is used.
	// The node must stay alive while it is linked. Destroy it only when IsLinked() is false.
	class EventListener {
	public:
		Callback::Function<void(Event event, ConnectionHandle connection)> onEvent;


		EventListener() = default;

		EventListener(const EventListener&) = delete;
		EventListener& operator=(const EventListener&) = delete;


		// True from AddEventListener() until the node is unlinked. A removal that is still waiting for the running event counts as linked.
		bool IsLinked() const {
			return linked;
		}


	protected:
		EventListener *next = nullptr;
		bool linked = false;
		bool removeRequested = false;

		friend class BleAdapter;
	};


	enum class IoCapability { None, DisplayOnly, KeyboardOnly, DisplayYesNo, KeyboardDisplay };


	struct Parameters {
		const char *deviceName = "VHAL";
		uint16 appearance = 0;
		bool bonding = false;
		bool secureConnections = true;

		// Asks for a pairing that is protected against a man in the middle. The device must show or take a number for it, so with
		// IoCapability::None SetParameters() returns invalidParameter.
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
		std::span<const uint8> advertisingData = {};

		// Raw scan response data, sent as given, at most maxLegacyDataSize bytes. Empty sends no scan response. When it is not
		// empty, it replaces the response the port builds from the name.
		std::span<const uint8> scanResponseData = {};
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


	// The central role. The timeout bounds the connection attempt: when it ends without a connection, ConnectFailed is raised.
	struct ConnectConfig {
		uint32 timeoutMs = 10000U;
	};


	// The longest timeout that ConnectConfig accepts.
	static constexpr uint32 maxConnectTimeoutMs = 60000U;


	// A service of a remote peer, as discovery finds it. The handles are the peer's, and the operations take them as they are.
	struct RemoteService {
		Uuid uuid;
		uint16 startHandle = 0;
		uint16 endHandle = 0;
	};


	// A characteristic of a remote peer. Discovery fills uuid, properties and the handles. The caller sets onNotify, which runs in
	// the BLE host task for each notification and indication while the characteristic is subscribed. value is valid only during
	// the call. The object must stay alive while it is subscribed.
	struct RemoteCharacteristic {
		Uuid uuid;
		Properties properties;
		uint16 declarationHandle = 0;
		uint16 valueHandle = 0;
		uint16 endHandle = 0;

		// The Client Characteristic Configuration (0x2902). DiscoverDescriptors() fills it; 0 when the peer has none.
		uint16 clientConfigurationHandle = 0;

		Callback::Function<void(ConnectionHandle connection, std::span<const uint8> value, bool indication)> onNotify;
	};


	// A descriptor of a remote peer's characteristic. Discovery fills uuid and handle.
	struct RemoteDescriptor {
		Uuid uuid;
		uint16 handle = 0;
	};


	// Runs in the BLE host task when an operation completes, with ok or the reason it failed.
	using CompletionCallback = Callback::Function<void(ResultStatus status)>;

	// Runs in the BLE host task when a discovery or a read completes. count is the number of entries the discovery stored in its
	// span, or the number of bytes a read stored in its buffer. bufferOverflow means the peer had more than the span or the buffer holds:
	// count is then the full span, or the full buffer.
	using CountCallback = Callback::Function<void(ResultStatus status, uint16 count)>;


	static constexpr uint8 fieldIncompleteUuids16 = 0x02;
	static constexpr uint8 fieldCompleteUuids16 = 0x03;
	static constexpr uint8 fieldIncompleteUuids128 = 0x06;
	static constexpr uint8 fieldCompleteUuids128 = 0x07;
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


private:
	// The listeners in the order they were added. A listener removed while an event runs stays linked, with removeRequested set,
	// until that event ends. eventDispatchDepth counts the events that are running, in any task.
	EventListener *eventListeners = nullptr;
	uint8 eventDispatchDepth = 0;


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


	// True when the advertising data lists the service: a 16-bit or a 128-bit UUID, in a complete or an incomplete list. Both ends send a
	// UUID with its least significant byte first, so the bytes in the data are in the opposite order of Uuid::bytes.
	static bool AdvertisesService(const uint8 *data, uint8 dataSize, const Uuid& service) {
		if (!service.IsValid()) {
			return false;
		}

		const uint8 fieldTypes[2] = {
			service.size == 2 ? fieldIncompleteUuids16 : fieldIncompleteUuids128,
			service.size == 2 ? fieldCompleteUuids16 : fieldCompleteUuids128
		};
		for (uint8 type : fieldTypes) {
			const uint8 *field = nullptr;
			uint8 fieldSize = 0;
			if (!FindAdvertisingField(data, dataSize, type, field, fieldSize)) {
				continue;
			}

			for (uint8 offset = 0; offset + service.size <= fieldSize; offset = static_cast<uint8>(offset + service.size)) {
				uint8 matching = 0;
				while (matching < service.size && field[offset + matching] == service.bytes[service.size - 1 - matching]) {
					matching++;
				}

				if (matching == service.size) {
					return true;
				}
			}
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


	// Starts the radio with the parameters. busy on a started radio. A call that is refused or fails changes nothing: GetParameters() keeps the
	// parameters that the radio uses, or used last.
	virtual ResultStatus SetParameters(Parameters val) {
		if (started) {
			return ResultStatus::busy;
		}

		// Without a display or a keyboard a stack pairs with no protection against a man in the middle, and says nothing.
		if (val.mitm && val.ioCapability == IoCapability::None) {
			return ResultStatus::invalidParameter;
		}

		Parameters previous = parameters;
		parameters = val;
		ResultStatus status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		} else if (!started) {
			parameters = previous;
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

	// How well the link is protected at this moment: Open, Encrypted, or Authenticated after a pairing that was protected against a man in
	// the middle. notSupported on a port that cannot tell.
	virtual Result<Security> GetSecurity(ConnectionHandle /*connection*/) {
		return ResultStatus::notSupported;
	}

	// Calls onResult for every advertising report until the scan stops.
	virtual ResultStatus StartScan(const ScanConfig& config, Callback::Function<void(const ScanResult& result)> onResult) = 0;
	virtual ResultStatus StopScan() = 0;

	virtual ResultStatus SetTxPower(int8 dBm) = 0;


	// Adds the listener to the end of the list. A listener that is already linked is left where it is, and a removal of it that
	// is still waiting is cancelled. A listener added while an event is raised receives that event only if the event has not yet
	// reached the end of the list. Returns ok.
	//
	// Rule for changes during dispatch: AddEventListener() and RemoveEventListener() may be called from any task while events
	// are raised. A removal that happens while an event is raised takes effect when that event ends: until then the listener is
	// skipped, and it stays linked, so IsLinked() stays true. Outside an event the removal is immediate. A listener may remove
	// itself, or another listener, from its own callback. Destroy a listener only when IsLinked() is false.
	ResultStatus AddEventListener(EventListener& listener) {
		System::CriticalSection(true);
		if (listener.linked) {
			listener.removeRequested = false;
		} else {
			listener.next = nullptr;
			EventListener **link = &eventListeners;
			while (*link != nullptr) {
				link = &(*link)->next;
			}

			*link = &listener;
			listener.linked = true;
		}

		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// Removes the listener. Returns notExist when it is not linked. See AddEventListener() for the rule during dispatch.
	ResultStatus RemoveEventListener(EventListener& listener) {
		ResultStatus status = ResultStatus::notExist;
		System::CriticalSection(true);
		if (listener.linked) {
			status = ResultStatus::ok;
			listener.removeRequested = true;
			if (eventDispatchDepth == 0) {
				UnlinkRequestedListeners();
			}
		}

		System::CriticalSection(false);
		return status;
	}


	// Central role. Connect() starts a connection attempt to the peer and returns at once. The attempt ends with Connected, with
	// ConnectFailed on a timeout or an error, or with ConnectCancelled after CancelConnect(). Returns invalidParameter for a
	// timeout of 0 or above maxConnectTimeoutMs.
	virtual ResultStatus Connect(const Address& /*peer*/, const ConnectConfig& /*config*/) {
		return ResultStatus::notSupported;
	}


	// Ends a connection attempt that is running. Returns ok when none is running. The attempt then ends with ConnectCancelled.
	virtual ResultStatus CancelConnect() {
		return ResultStatus::notSupported;
	}


	// GATT client. Every operation below starts and returns at once, and completes through its callback in the BLE host task.
	// One operation runs per connection: a second one on the same connection returns busy until the first has completed. The
	// operations that complete with a callback do not run the callback before they return, so the caller may start the next
	// operation from it. Each span or buffer must stay valid until its callback has run.
	//
	// A discovery that finds more entries than its span holds completes with bufferOverflow, and count is the full span. The
	// operation still runs to the end of the peer's table.
	virtual ResultStatus DiscoverServices(ConnectionHandle /*connection*/, std::span<RemoteService> /*services*/, CountCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Discovers the services with the UUID. Otherwise as DiscoverServices().
	virtual ResultStatus DiscoverService(ConnectionHandle /*connection*/, const Uuid& /*uuid*/, std::span<RemoteService> /*services*/, CountCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Discovers the characteristics of the service, and sets each one's endHandle to the last handle before the next characteristic.
	virtual ResultStatus DiscoverCharacteristics(ConnectionHandle /*connection*/, const RemoteService& /*service*/, std::span<RemoteCharacteristic> /*characteristics*/, CountCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Discovers the descriptors of the characteristic. The characteristic must come from DiscoverCharacteristics(), which sets its endHandle.
	// It also sets clientConfigurationHandle when the peer has a Client Characteristic Configuration. A characteristic whose value is the
	// last handle of its range has no descriptors to discover, and the call returns notExist without a callback.
	virtual ResultStatus DiscoverDescriptors(ConnectionHandle /*connection*/, RemoteCharacteristic& /*characteristic*/, std::span<RemoteDescriptor> /*descriptors*/, CountCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Reads the value into buffer, and count is the number of bytes stored. Returns notSupported when the characteristic is not readable.
	virtual ResultStatus ReadCharacteristic(ConnectionHandle /*connection*/, const RemoteCharacteristic& /*characteristic*/, std::span<uint8> /*buffer*/, CountCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Writes the value with a response. Returns notSupported when the characteristic is not writable.
	virtual ResultStatus WriteCharacteristic(ConnectionHandle /*connection*/, const RemoteCharacteristic& /*characteristic*/, std::span<const uint8> /*value*/, CompletionCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Writes the value without a response. The peer does not reply, so there is no callback and the call does not take the operation
	// slot of the connection. The call returns when the stack has queued the write.
	virtual ResultStatus WriteCharacteristicWithoutResponse(ConnectionHandle /*connection*/, const RemoteCharacteristic& /*characteristic*/, std::span<const uint8> /*value*/) {
		return ResultStatus::notSupported;
	}


	// Writes the Client Characteristic Configuration to start notifications, or indications when indicate is set. Returns notExist
	// when DiscoverDescriptors() has not found the configuration, and notSupported when the characteristic lacks the property.
	// Returns busy when the characteristic is already subscribed or being subscribed on the connection. Notifications reach
	// characteristic.onNotify from then on.
	virtual ResultStatus Subscribe(ConnectionHandle /*connection*/, RemoteCharacteristic& /*characteristic*/, bool /*indicate*/, CompletionCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}


	// Clears the Client Characteristic Configuration. The subscription ends when the call completes, whatever its status.
	virtual ResultStatus Unsubscribe(ConnectionHandle /*connection*/, RemoteCharacteristic& /*characteristic*/, CompletionCallback /*onComplete*/) {
		return ResultStatus::notSupported;
	}

	// Drives radios that have no task of their own (external chips polled by the application).
	// Ports with their own task leave it empty; calling it is always safe.
	virtual void Process() { }


protected:
	virtual ResultStatus Initialization() = 0;


	// Raises an event for the ports. onEvent runs first, then every listener in the order they were added. Runs in the BLE host task.
	inline void RaiseEvent(Event event, ConnectionHandle connection) {
		if (onEvent != nullptr) {
			onEvent(event, connection);
		}

		DispatchToListeners(event, connection);
	}


private:
	// Calls each listener that is not marked for removal. The next node is read under the lock before the call, and a node is
	// unlinked only when no dispatch runs, so the walk stays on linked nodes while a listener changes the list.
	void DispatchToListeners(Event event, ConnectionHandle connection) {
		System::CriticalSection(true);
		eventDispatchDepth++;
		EventListener *current = eventListeners;
		System::CriticalSection(false);

		while (current != nullptr) {
			System::CriticalSection(true);
			bool callable = !current->removeRequested;
			EventListener *following = current->next;
			System::CriticalSection(false);

			if (callable && current->onEvent != nullptr) {
				current->onEvent(event, connection);
			}

			current = following;
		}

		System::CriticalSection(true);
		eventDispatchDepth--;
		if (eventDispatchDepth == 0) {
			UnlinkRequestedListeners();
		}

		System::CriticalSection(false);
	}


	// The caller holds the critical section, and no dispatch runs.
	void UnlinkRequestedListeners() {
		EventListener **link = &eventListeners;
		while (*link != nullptr) {
			EventListener *current = *link;
			if (current->removeRequested) {
				*link = current->next;
				current->next = nullptr;
				current->linked = false;
				current->removeRequested = false;
			} else {
				link = &current->next;
			}
		}
	}
};
