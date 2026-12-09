#include "app/Application.hpp"

#include <iostream>

int main(int /*argc*/, char* /*argv*/[]) {
    client::Application app;
    if (!app.init("Client for Super NES Emulator with Rollback Netcode", 1280, 720)) {
        std::cerr << "Failed to initialize application.\n";
        return 1;
    }
    return app.run();
}
