#pragma once
#include <Board.h>
#include <UsbNetwork/Network/NetworkStack.h>
#include <OS/Thread.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Utilities/DataTypes.h>


namespace DemoUsbNetwork {
	// The page at "/": a small HTML text without outside resources.
	void IndexPage(HttpExchange& exchange);
	// "/status": JSON with the uptime, the unused stack of each thread, the counters of the NCM link and of the TCP/IP stack. The text is built
	// in a buffer of fixed size, and the stack is held only while its counters are copied.
	void StatusPage(HttpExchange& exchange);
	// "/bytes?count=N": a stream of N bytes of a pattern, with 1 to 1048576 bytes accepted.
	void BytesPage(HttpExchange& exchange);


	// The routes are named by a function: this header is included by several files, and a lambda written here would be a
	// different type in each of them (see the CompileTime page of the wiki, "Builder arguments").
	inline constexpr HttpRouteBuilder BuildWebRoutes() {
		return HttpRouteBuilder()
			.Get("/", &IndexPage)
			.Get("/status", &StatusPage)
			.Get("/bytes", &BytesPage);
	}


	using WebRoutes = HttpRouteSet<&BuildWebRoutes>;


	// Two connections of the HTTP server, 256 bytes for a request line and 128 for the captured headers, and the gathering buffer of the board.
	using WebServer = HttpServer<WebRoutes, 2, 256, 128, Board::HttpWriteBufferBytes>;


	// The HTTP server's thread. It opens port 80 when the link is up, then serves for the life of the program.
	class WebThread : public OS::ThreadStatic<OS::StackWords(Board::WebStackWords)> {
	public:
		explicit WebThread(Runner& runner);
		WebThread(const WebThread&) = delete;
		WebThread& operator=(const WebThread&) = delete;


		void Execute() override;


	private:
		Runner& runner;
		WebListener listener;
		WebServer server;
	};
}
