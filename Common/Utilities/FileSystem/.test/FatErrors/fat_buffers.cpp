// expect: FatFileSystem: the path and name buffers hold at least one byte
// one error
#include <Utilities/FileSystem/Fat/FatFileSystem.h>

FatFileSystem<512, 4, 2, 0> fileSystem;
