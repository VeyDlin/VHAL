#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include "FatImage.h"
#include "FatTestDisk.h"
#include <utility>
#include <vector>


// A valid image of the requested FAT type and the medium that holds it, shared by the malformed-volume and mutation tests.

namespace FatTest {


struct Fixture {
	Layout layout;
	Disk disk;


	Fixture(FileSystemType type, uint32 clusters, std::vector<EntrySpec> entries)
		: layout(),
		  disk(512, MakeDisk(layout, type, clusters, std::move(entries))) {
	}


	static std::vector<uint8> MakeDisk(Layout& layout, FileSystemType type, uint32 clusters, std::vector<EntrySpec> entries) {
		Image image(type, 512, 1, clusters);
		image.Build(std::move(entries));
		layout = image.GetLayout();
		return image.Bytes();
	}
};
}
