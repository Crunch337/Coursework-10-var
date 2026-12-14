/**
 * Курсовая работа: Вариант № 10.
 * Тема: исследование способов пополнения товарных запасов магазина.
 *
 * Точка входа приложения. Все классы модели объявлены в store_sim.hpp
 * и реализованы в store_sim.cpp.
 */

#include <exception>
#include <iostream>

#include "store_sim.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    try {
        storesim::CliOptions options = storesim::CliParser::parse(argc, argv);
        if (options.showHelp) {
            storesim::CliParser::printUsage(std::cout);
            return 0;
        }
        if (options.runSelfTests) {
            return storesim::runSelfTests(std::cout);
        }

        storesim::Application application(options);
        return application.run();
    } catch (const std::exception& error) {
        std::cerr << "Ошибка: " << error.what() << "\n";
        return 1;
    }
}
