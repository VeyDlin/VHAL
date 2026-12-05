// expect: FatFileSystem: the open file table holds 1 to 65535 files
// one error
#include <Utilities/FileSystem/Fat/FatFileSystem.h>

FatFileSystem<512, 0> fileSystem;
