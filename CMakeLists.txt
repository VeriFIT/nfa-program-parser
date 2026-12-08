# CMAKE_CXX_STANDARD 23 needs CMake 3.20.
cmake_minimum_required (VERSION 3.20...3.31)
project (nfa-emp-interpreter)

# Mata's headers have used C++23 since v1.32.45-dev.21.
set (CMAKE_CXX_STANDARD 23)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

# The interpreters on mata (mata, mata-bdd, mata-nft, debug) are built by
# default. The others are opt-in, each finding its library like libmata (e.g.
# through CMAKE_PREFIX_PATH); vata, awali, openfst and foma read their inputs
# with libmata too, cudd and mona do not need it.
option(MATA_INTERPRETERS "Build the interpreters on mata (mata, mata-bdd, mata-nft, debug)" ON)
option(VATA_INTERPRETER "Build vata-emp-interpreter (needs libvata and Boost headers)" OFF)
option(AWALI_INTERPRETER "Build awali-emp-interpreter (needs awali's libawalidyn)" OFF)
option(CUDD_INTERPRETER "Build cudd-emp-interpreter (needs CUDD's libcudd)" OFF)
option(MONA_INTERPRETER "Build mona-emp-interpreter (needs MONA's libmonadfa, libmonabdd and libmonamem)" OFF)
option(OPENFST_INTERPRETER "Build openfst-nft-emp-interpreter (needs OpenFst's libfst)" OFF)
option(FOMA_INTERPRETER "Build foma-nft-emp-interpreter (needs foma's libfoma)" OFF)
if (MATA_INTERPRETERS OR VATA_INTERPRETER OR AWALI_INTERPRETER OR OPENFST_INTERPRETER OR FOMA_INTERPRETER)
    find_library(LIBMATA mata REQUIRED)
    find_path(MATA_INCLUDE_DIR NAMES mata/nfa/nfa.hh REQUIRED)
endif()
if (VATA_INTERPRETER)
    find_library(LIBVATA vata REQUIRED)
    find_path(VATA_INCLUDE_DIR NAMES vata/explicit_tree_aut.hh REQUIRED)
    find_package(Boost REQUIRED CONFIG)
endif()
if (AWALI_INTERPRETER)
    find_library(LIBAWALI awalidyn REQUIRED)
    find_path(AWALI_INCLUDE_DIR NAMES awali/dyn.hh REQUIRED)
endif()
if (CUDD_INTERPRETER)
    find_library(LIBCUDD cudd REQUIRED)
    find_path(CUDD_INCLUDE_DIR NAMES cudd.h REQUIRED)
endif()
if (MONA_INTERPRETER)
    find_library(LIBMONADFA monadfa REQUIRED)
    find_library(LIBMONABDD monabdd REQUIRED)
    find_library(LIBMONAMEM monamem REQUIRED)
    find_path(MONA_INCLUDE_DIR NAMES mona/dfa.h REQUIRED)
endif()
if (OPENFST_INTERPRETER)
    find_library(LIBFST fst REQUIRED)
    find_path(OPENFST_INCLUDE_DIR NAMES fst/fstlib.h REQUIRED)
endif()
if (FOMA_INTERPRETER)
    find_library(LIBFOMA foma REQUIRED)
    find_path(FOMA_INCLUDE_DIR NAMES fomalib.h REQUIRED)
    # A static libfoma reads compressed networks with zlib.
    find_package(ZLIB REQUIRED)
endif()

add_subdirectory(src/cpp)

# The tests of the Mata Script interpreters run the ones on mata.
option(BUILD_TESTING "Add the tests of the Mata Script interpreters to CTest" OFF)
if (BUILD_TESTING AND MATA_INTERPRETERS)
    enable_testing()
    add_subdirectory(tests/matasc)
endif()
