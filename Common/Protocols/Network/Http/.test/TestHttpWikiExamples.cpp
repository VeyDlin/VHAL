// Every C++ snippet of the HttpServer wiki page compiles here. The snippets are copied from .wiki/Common/Protocols/Network/Http/HttpServer.md,
// in the same order, each group in its own namespace because the names repeat. The functions are never called: this test checks that
// the code compiles.
#include <VHAL.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Utilities/DataTypes.h>
#include <cstdio>
#include <span>
#include <string_view>


namespace WikiSetDevice {
void SetDevice(HttpExchange& exchange) {
    uint32 channel = 0U;
    if (!exchange.ReadParameter("channel", channel)) {
        return;
    }

    exchange.Respond(204U, std::string_view());
}
}


namespace WikiImageUpload {
// The writer of the image. Its bytes go in order. The object has static storage, and the callbacks use it by name.
class ImageWriter {
public:
    void Write(std::span<const uint8> piece) {
        size += static_cast<uint32>(piece.size());
    }

    void Discard() {
        size = 0U;
    }

    uint32 Size() const {
        return size;
    }

private:
    uint32 size = 0U;
};

ImageWriter image;

// Each piece of the body goes to the writer while the request is read.
void UploadPiece(std::span<const uint8> piece) {
    image.Write(piece);
}

// Runs once the whole body has arrived.
void UploadAnswer(HttpExchange& exchange) {
    exchange.Respond(204U, std::string_view());
}

// The upload did not finish, so the partial image is dropped.
void UploadAbandoned() {
    image.Discard();
}

void UploadHandler(HttpExchange& exchange) {
    exchange.ReceiveBody(&UploadPiece);
    exchange.RespondLater(&UploadAnswer, &UploadAbandoned, 10000U);
}
}


namespace WikiSelfTest {
// A command that the device runs on its own. Start() begins it. The device's own task calls Finish() when it is done.
class SelfTestCommand {
public:
    void Start() {
        ready = false;
    }

    void Finish() {
        ready = true;
    }

    bool Ready() const {
        return ready;
    }

private:
    bool ready = false;
};

SelfTestCommand selfTest;

// Answers nothing until the result is there.
void SelfTestStep(HttpExchange& exchange) {
    if (!selfTest.Ready()) {
        return;
    }

    exchange.Respond(200U, std::string_view("passed"));
}

// Starts the command, and leaves the answer to the step. A command that is not done after 60 s gets 500.
void SelfTestHandler(HttpExchange& exchange) {
    selfTest.Start();
    exchange.RespondLater(&SelfTestStep, nullptr, 60000U);
}
}


int main() {
    std::printf("TestHttpWikiExamples: every snippet compiled\n");
    return 0;
}
