// The concurrent singleWriter test built with VHAL_SINGLE_CORE, set on the target by CMakeLists.txt. The host runs both threads on
// separate cores, so this build checks the compiler-fence form's behaviour on the host; it does not prove the form's ordering, which
// holds only on one core.
#include "TestRingSingleWriterThreads.cpp"
