#include <iostream>
#include <fstream>
#include <filesystem>
#include <unordered_map>
#include <chrono>
#include <exception>
#include <sstream>
#include <map>
#include <vector>
#include <functional>
#include <stdexcept>

#include <mata/nfa/nfa.hh>
#include <mata/parser/inter-aut.hh>
#include <mata/parser/mintermization.hh>

#include "interpreter/parser.h"
#include "interpreter/interpreter.h"
#include "utils/mata_load.hh"



int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "error: Program expects at least one argument, try '--help' for help" << std::endl;
        return -1;
    }

    if (std::string(argv[1]) == "-h" || std::string(argv[1]) == "--help") {
        std::cout << "arguments: input.emp|input.matasc [--param=NAME=VALUE]* [aut.mata]*" << std::endl;
        return 0;
    }

    std::string program = std::string(argv[1]);
    std::vector<std::string> automata;
    for(size_t i = 2; i < argc; i++) {
        automata.push_back(std::string(argv[i]));
    }

    Instance<std::string> dbgInst;
    dbgInst.load = bench::load_through_mata([](const mata::nfa::Nfa& t, const std::string& filename) -> std::string {
        std::cout << "load(aut)" << std::endl;
        return "aut";
    });
    dbgInst.intersection = [](const std::string& a1, const std::string& a2) -> std::string {
        std::string res = "intersection (" + a1 + ", " + a2 + ")";
        std::cout << res << std::endl;
        return res;
    };
    dbgInst.is_empty = [](const std::string& a1) -> bool {
        std::cout << "is_empty (" + a1 + ")" << std::endl;
        return true;
    };

    if (matasc::is_script(program)) {
        return run_script(program, dbgInst, automata);
    }

    std::ifstream input(program);
    if (!input.is_open()) {
        std::cerr << "error: could not open file " << program << std::endl;
        return -1;
    }

    try {
        Interpreter<std::string> interpret(dbgInst, automata);
        interpret.run_program(input); 
    } catch (const std::exception &exc) {
        std::cerr << "error: " << exc.what();
        return -1;
    }
}