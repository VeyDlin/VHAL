// expect: FatFileSystem: the directory table holds 1 to 65535 directories
// one error
#include <Utilities/FileSystem/Fat/FatFileSystem.h>

FatFileSystem<512, 4, 0> fileSystem;
