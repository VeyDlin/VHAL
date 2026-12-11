#pragma once
#include <VHAL.h>
#include <Utilities/Bootloader/ImageCore.h>
#include <Utilities/Bootloader/Loader/AESFLASHBootloader.h>
#include <Utilities/Bootloader/Loader/FLASHBootloader.h>
#include <Utilities/Crypto/AES/AES.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <utility>
#include <vector>


// The simulator's bootloader core. The VUB device binds its core at compile time (Device<Core, core, ...>), but the simulator reads its
// region, cipher and key from argv, so the core is an adapter: one static object of this type, holding the real loader that main (or a
// test) constructs at run time. The device calls the members below, and each one forwards to the emplaced loader.
//
// A call before a loader is emplaced is a programming error of the simulator, and it aborts. The packet protocol path builds its loader
// locally and does not use this adapter.

// The erase step of the simulated flash: one call of OnEraseIteration erases this many bytes.
constexpr uint32 SimulatorEraseStep = 0x1000;


// The hook of the simulator's START and RESET: the program sets it (main exits the process). Unset, the start answers true.
inline bool (*simulatorStartHook)() = nullptr;


// A loader of the simulator: no jump on a start, and an erase that steps through the flash adapter.
template<typename Base>
class SimulatorLoader : public Base {
public:
	template<typename... Args>
	explicit SimulatorLoader(Args&&... args) : Base(std::forward<Args>(args)...) { }


protected:
	bool OnCheckBootloaderRequest() const override {
		return true;
	}


	bool OnStartApplication() override {
		if (simulatorStartHook == nullptr) {
			return true;
		}

		return simulatorStartHook();
	}


	ResultStatus OnEraseIteration(uint32 address, uint32 endAddress, uint32 /*iteration*/, uint32& bytesErased) override {
		uint32 chunk = std::min(SimulatorEraseStep, endAddress - address);
		ResultStatus status = this->flashAdapter.Erase(address, chunk);

		if (status != ResultStatus::ok) {
			return status;
		}

		bytesErased = chunk;

		if (address + chunk >= endAddress) {
			return ResultStatus::ok;
		}

		return ResultStatus::inProgress;
	}
};


class SimulatorCore {
public:
	using PlainLoader = SimulatorLoader<FLASHBootloader<>>;

	template<AESKeySize KeySize>
	using AesLoader = SimulatorLoader<AESFLASHBootloader<KeySize>>;

	// The types the device names of its core. They are the core's own, so the device's status is the default accumulator's.
	using BootloaderStatus = ImageCore<>::BootloaderStatus;
	using FirmwareHeader = ImageCore<>::FirmwareHeader;
	using ImageInfo = ImageCore<>::ImageInfo;
	using ImageStatus = ImageCore<>::ImageStatus;
	using ReadResult = ImageCore<>::ReadResult;
	using UserDataResult = ImageCore<>::UserDataResult;


	// Constructs the plain FLASH loader of the region. Only one loader is emplaced, and a second emplace aborts.
	void EmplacePlain(AFLASH& flash, uint32 startAddress, uint32 size, uint32 alignment) {
		RequireNoLoader();
		plain.emplace(flash, startAddress, size, alignment);
	}


	// Constructs the AES loader of the key size keyBits (128, 192 or 256). The key holds keyBits / 8 bytes, as the loader checks.
	void EmplaceAes(AFLASH& flash, uint32 keyBits, AESMode mode, const std::vector<uint8>& key, uint32 startAddress, uint32 size,
		const std::array<uint8, 16>& iv)
	{
		RequireNoLoader();

		if (keyBits == 128) {
			aes128.emplace(flash, mode, key, startAddress, size, iv);
		} else if (keyBits == 192) {
			aes192.emplace(flash, mode, key, startAddress, size, iv);
		} else {
			aes256.emplace(flash, mode, key, startAddress, size, iv);
		}
	}


	// The emplaced loader, for the settings the program makes on it (the user data handler, the update policy). Aborts when none is emplaced.
	ImageCore<>& Loader() {
		if (plain.has_value()) {
			return *plain;
		}

		if (aes128.has_value()) {
			return *aes128;
		}

		if (aes192.has_value()) {
			return *aes192;
		}

		return LoaderOfAes256();
	}


	// The forwarded members. Each one is a public member of ImageCore, which the device and the sink call.
	bool IsBusy() const {
		return ConstLoader().IsBusy();
	}


	std::optional<BootloaderStatus> EraseStep() {
		return Loader().EraseStep();
	}


	BootloaderStatus BeginErase() {
		return Loader().BeginErase();
	}


	BootloaderStatus WriteGate(size_t size) {
		return Loader().WriteGate(size);
	}


	BootloaderStatus WriteUnchecked(std::span<const uint8> data) {
		return Loader().WriteUnchecked(data);
	}


	void FailWriteStream(BootloaderStatus status) {
		Loader().FailWriteStream(status);
	}


	BootloaderStatus ReadGate() const {
		return ConstLoader().ReadGate();
	}


	ReadResult ReadUnchecked(uint32 offset, std::span<uint8> destination) {
		return Loader().ReadUnchecked(offset, destination);
	}


	BootloaderStatus FinalizeGate() {
		return Loader().FinalizeGate();
	}


	BootloaderStatus FinalizeUnchecked(std::optional<FirmwareHeader> expected) {
		return Loader().FinalizeUnchecked(expected);
	}


	BootloaderStatus Verify() {
		return Loader().Verify();
	}


	uint32 WrittenBytes() const {
		return ConstLoader().WrittenBytes();
	}


	ImageInfo Info() {
		return Loader().Info();
	}


	ImageStatus Status() const {
		return ConstLoader().Status();
	}


	BootloaderStatus Start() {
		return Loader().Start();
	}


	void ScheduleStart() {
		Loader().ScheduleStart();
	}


	void ScheduleReset() {
		Loader().ScheduleReset();
	}


	void RunScheduled() {
		Loader().RunScheduled();
	}


	BootloaderStatus Unlock(std::span<const uint8> password) {
		return Loader().Unlock(password);
	}


	UserDataResult UserData(std::span<const uint8> payload) {
		return Loader().UserData(payload);
	}


	BootloaderStatus SetInitializationVector(std::span<const uint8> initializationVector) {
		return Loader().SetInitializationVector(initializationVector);
	}


private:
	std::optional<PlainLoader> plain;
	std::optional<AesLoader<AESKeySize::AES128>> aes128;
	std::optional<AesLoader<AESKeySize::AES192>> aes192;
	std::optional<AesLoader<AESKeySize::AES256>> aes256;


	void RequireNoLoader() const {
		if (plain.has_value() || aes128.has_value() || aes192.has_value() || aes256.has_value()) {
			Abort("a loader is already emplaced in the simulator core");
		}
	}


	ImageCore<>& LoaderOfAes256() {
		if (aes256.has_value()) {
			return *aes256;
		}

		Abort("no loader is emplaced in the simulator core");
	}


	const ImageCore<>& ConstLoader() const {
		if (plain.has_value()) {
			return *plain;
		}

		if (aes128.has_value()) {
			return *aes128;
		}

		if (aes192.has_value()) {
			return *aes192;
		}

		if (aes256.has_value()) {
			return *aes256;
		}

		Abort("no loader is emplaced in the simulator core");
	}


	[[noreturn]] static void Abort(const char* message) {
		std::fprintf(stderr, "vboot-sim: internal error: %s\n", message);
		std::abort();
	}
};
