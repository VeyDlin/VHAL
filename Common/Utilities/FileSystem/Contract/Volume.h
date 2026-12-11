#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <type_traits>
#include <variant>


// A volume over a compile-time list of file system modules. The list is the template arguments, so a build links only the
// modules it names. The std::variant holds the largest module, so sizeof(Volume) is the size of the largest module plus the
// mounted flag, and the size rows report that cost.
//
// Mount tries the alternatives in list order: each is constructed and its Mount is called. A module that does not recognize the
// volume returns notRecognized, the variant takes the next alternative, and the first module that returns ok is the mounted
// one. Another error ends the search with that error.
//
//   Volume<FatFileSystem<512, 4, 128>> volume;
//   ResultStatus status = volume.Mount(disk);
//   if (status == ResultStatus::ok) {
//       FileHandle file;
//       volume.Interface().Open("/readme.txt", OpenMode::read, file);
//   }
template<typename... Modules>
class Volume {
	static_assert(sizeof...(Modules) > 0, "Volume: the module list holds at least one file system");
	static_assert((std::is_base_of_v<IFileSystem, Modules> && ...), "Volume: every module implements IFileSystem");


public:
	Volume() = default;
	Volume(const Volume&) = delete;
	Volume& operator=(const Volume&) = delete;
	Volume(Volume&&) = delete;
	Volume& operator=(Volume&&) = delete;


	// Mounts the first module that recognizes volume. ok; notRecognized when no module does; the first error of a module other
	// than notRecognized; deviceOrResourceBusy when the volume is already mounted.
	ResultStatus Mount(IBlockDevice& volume, MountOptions options = {}) {
		if (mounted) {
			return ResultStatus::deviceOrResourceBusy;
		}

		ResultStatus result = ResultStatus::notRecognized;
		TryMount<Modules...>(volume, options, result);
		mounted = result == ResultStatus::ok;
		return result;
	}


	// Unmounts the mounted module. ok, or noInit when no module is mounted.
	ResultStatus Unmount() {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		ResultStatus result = Current<Modules...>()->Unmount();
		mounted = false;
		return result;
	}


	// The mounted module. Only valid after Mount returned ok.
	IFileSystem& Interface() {
		return *Current<Modules...>();
	}


	const IFileSystem& Interface() const {
		return *Current<Modules...>();
	}


	bool IsMounted() const {
		return mounted;
	}


	// Formats device with the module Module, which the list must name, through Module::Format(device, options). Options is the module's
	// options type. The module's formatter is linked only where this is called, so a build that only mounts links none of it.
	//
	//   ResultStatus status = Volume<FatFileSystem<>>::Format<FatFileSystem<>>(disk, options);
	template<typename Module, typename Options>
	static ResultStatus Format(IBlockDevice& device, const Options& options) {
		static_assert((std::is_same_v<Module, Modules> || ...), "Volume: Format takes a module of the list");
		return Module::Format(device, options);
	}


private:
	template<typename First, typename... Rest>
	void TryMount(IBlockDevice& volume, MountOptions options, ResultStatus& result) {
		First& module = storage.template emplace<First>();
		result = module.Mount(volume, options);
		if (result != ResultStatus::notRecognized) {
			return;
		}

		if constexpr (sizeof...(Rest) > 0) {
			TryMount<Rest...>(volume, options, result);
		}
	}


	// The alternative that holds the module. The variant always holds one (it is never valueless without exceptions), so the search
	// finds it; std::get_if does not throw, where std::get and std::visit would call abort on a failed access.
	template<typename First, typename... Rest>
	IFileSystem* Current() {
		if (First* module = std::get_if<First>(&storage)) {
			return module;
		}

		if constexpr (sizeof...(Rest) > 0) {
			return Current<Rest...>();
		}

		return nullptr;
	}


	template<typename First, typename... Rest>
	const IFileSystem* Current() const {
		if (const First* module = std::get_if<First>(&storage)) {
			return module;
		}

		if constexpr (sizeof...(Rest) > 0) {
			return Current<Rest...>();
		}

		return nullptr;
	}


	std::variant<Modules...> storage;
	bool mounted = false;
};
