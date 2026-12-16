if (MATA_INTERPRETERS)
    add_executable(debug-emp-interpreter
        interpreter_debug.cc)
    add_executable(mata-emp-interpreter
        interpreter_mata.cc)
    add_executable(mata-bdd-emp-interpreter
        interpreter_mata_bdd.cc)
    add_executable(mata-nft-emp-interpreter
        interpreter_mata_nft.cc)
    # Interval NFAs (mata::nfaintv) arrived in mata v1.32.45-dev.377.
    if (EXISTS ${MATA_INCLUDE_DIR}/mata/nfaintv/nfaintv.hh)
        add_executable(mata-intv-emp-interpreter
            interpreter_mata_intv.cc)
        target_include_directories(mata-intv-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR})
    endif()

    target_include_directories(debug-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR})
    target_include_directories(mata-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR})
    target_include_directories(mata-bdd-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR})
    target_include_directories(mata-nft-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR})

    # When libmata comes from its CMake package it already carries mimalloc;
    # when MATA_LINK is a bare archive, add it so malloc is interposed.
    if (NOT TARGET mata::libmata AND MALLOCLINK)
        set(MATA_LINK ${MATA_LINK} ${MALLOCLINK})
    endif()
    target_link_libraries(debug-emp-interpreter PUBLIC ${MATA_LINK})
    target_link_libraries(mata-emp-interpreter PUBLIC ${MATA_LINK})
    target_link_libraries(mata-bdd-emp-interpreter PUBLIC ${MATA_LINK})
    target_link_libraries(mata-nft-emp-interpreter PUBLIC ${MATA_LINK})
    if (TARGET mata-intv-emp-interpreter)
        target_link_libraries(mata-intv-emp-interpreter PUBLIC ${MATA_LINK})
    endif()
endif()

if (VATA_INTERPRETER)
    add_executable(vata-emp-interpreter
        interpreter_vata.cc)
    target_include_directories(vata-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR} ${VATA_INCLUDE_DIR})
    target_link_libraries(vata-emp-interpreter PUBLIC ${LIBMATA} ${LIBVATA} Boost::headers)
endif()

if (AWALI_INTERPRETER)
    add_executable(awali-emp-interpreter
        interpreter_awali.cc)
    target_include_directories(awali-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR} ${AWALI_INCLUDE_DIR})
    target_link_libraries(awali-emp-interpreter PUBLIC ${LIBMATA} ${LIBAWALI})
endif()

if (CUDD_INTERPRETER)
    add_executable(cudd-emp-interpreter
        interpreter_cudd.cc)
    target_include_directories(cudd-emp-interpreter PRIVATE ${CUDD_INCLUDE_DIR})
    target_link_libraries(cudd-emp-interpreter PUBLIC ${LIBCUDD})
endif()

if (MONA_INTERPRETER)
    add_executable(mona-emp-interpreter
        interpreter_mona.cc)
    target_include_directories(mona-emp-interpreter PRIVATE ${MONA_INCLUDE_DIR})
    target_link_libraries(mona-emp-interpreter PUBLIC ${LIBMONADFA} ${LIBMONABDD} ${LIBMONAMEM})
endif()

if (OPENFST_INTERPRETER)
    add_executable(openfst-nft-emp-interpreter
        interpreter_openfst.cc)
    target_include_directories(openfst-nft-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR} ${OPENFST_INCLUDE_DIR})
    target_link_libraries(openfst-nft-emp-interpreter PUBLIC ${LIBMATA} ${LIBFST} ${CMAKE_DL_LIBS})
endif()

if (FOMA_INTERPRETER)
    add_executable(foma-nft-emp-interpreter
        interpreter_foma.cc)
    target_include_directories(foma-nft-emp-interpreter PRIVATE ${MATA_INCLUDE_DIR} ${FOMA_INCLUDE_DIR})
    target_link_libraries(foma-nft-emp-interpreter PUBLIC ${LIBMATA} ${LIBFOMA} ZLIB::ZLIB)
endif()
