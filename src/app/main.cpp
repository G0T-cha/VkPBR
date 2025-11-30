#include "app/HelloTriangleApplication.hpp"
#include "app/PBRApplication.hpp"
#include <iostream>
#include <stdexcept>
#include <cstdlib>

int main() {
    //HelloTriangleApplication app;
    PBRApplication app;
    try {
        app.run();
    }
    catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}