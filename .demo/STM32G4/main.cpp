#include <Application.h>


int main(void) {
	ResultStatus consoleStatus = Bsp::Init();
	Application::Run(consoleStatus);
	return 0;
}
