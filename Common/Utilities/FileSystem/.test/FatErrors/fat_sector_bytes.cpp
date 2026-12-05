// expect: FatFileSystem: SectorBytes is a power of two of at least 512 bytes
// one error
#include <Utilities/FileSystem/Fat/FatFileSystem.h>

FatFileSystem<256> fileSystem;
