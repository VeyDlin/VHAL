#pragma once
#include <cstdio>
#include <string_view>
#include <vector>


// The small test runner of the database tests. A test is a function registered by EBDB_TEST, and a check is EBDB_CHECK. Each test file
// has its own main, which runs every test it registered and returns 1 when a check failed.


namespace EBDB::Test {


// A test is a function registered by EBDB_TEST. Registration order is the run order.
struct TestCase {
	const char* name;
	void (*body)();
};


inline std::vector<TestCase>& Registry() {
	static std::vector<TestCase> registry;
	return registry;
}


// Number of failed checks since the start of the run.
inline int& FailedChecks() {
	static int count = 0;
	return count;
}


struct Registrar {
	Registrar(const char* name, void (*body)()) {
		Registry().push_back(TestCase {name, body});
	}
};


inline void ReportFailedCheck(const char* file, int line, const char* expression) {
	FailedChecks() += 1;
	std::fprintf(stderr, "%s:%d: check failed: %s\n", file, line, expression);
}


// Runs every registered test whose name contains the first argument, or all of them when there is none. Returns 0 when every check passed.
inline int RunAllTests(int argc, char** argv) {
	const std::string_view filter = argc > 1 ? std::string_view(argv[1]) : std::string_view();
	int ran = 0;
	int failedTests = 0;
	for (const TestCase& test : Registry()) {
		if (!filter.empty() && std::string_view(test.name).find(filter) == std::string_view::npos) {
			continue;
		}
		const int failuresBefore = FailedChecks();
		std::printf("[ RUN  ] %s\n", test.name);
		test.body();
		ran += 1;
		if (FailedChecks() != failuresBefore) {
			failedTests += 1;
			std::printf("[ FAIL ] %s\n", test.name);
		} else {
			std::printf("[ OK   ] %s\n", test.name);
		}
	}
	std::printf("%d test(s) run, %d failed, %d check(s) failed\n", ran, failedTests, FailedChecks());
	return failedTests == 0 ? 0 : 1;
}


}  // namespace EBDB::Test


#define EBDB_TEST(testName) \
	static void testName(); \
	static const ::EBDB::Test::Registrar testName##Registration(#testName, &testName); \
	static void testName()

#define EBDB_CHECK(condition) \
	do { \
		if (!(condition)) { \
			::EBDB::Test::ReportFailedCheck(__FILE__, __LINE__, #condition); \
		} \
	} while (false)
