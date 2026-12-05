// expect: Volume: every module implements IFileSystem
#include <Utilities/FileSystem/Contract/Volume.h>

struct NotAModule {
};


Volume<NotAModule> volume;
