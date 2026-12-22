# The Mata Script interpreters: each test runs scripts/<script>.matasc (or
# scripts/<script>.emp, given EMP) with the given inputs from automata/ and
# compares its standard output with expected/<name>.out (expected/<EXPECTED>.out,
# given EXPECTED), its exit status with STATUS (0 by default) and its standard
# error with the regex STDERR.
function(matasc_test name interpreter script)
    cmake_parse_arguments(TEST "EMP" "STATUS;STDERR;EXPECTED" "ARGS" ${ARGN})
    if (NOT DEFINED TEST_STATUS)
        set(TEST_STATUS 0)
    endif()
    set(extension .matasc)
    if (TEST_EMP)
        set(extension .emp)
    endif()
    if (NOT DEFINED TEST_EXPECTED)
        set(TEST_EXPECTED ${name})
    endif()
    list(JOIN TEST_ARGS "|" args)
    set(stderr)
    if (DEFINED TEST_STDERR)
        set(stderr "-DSTDERR=${TEST_STDERR}")
    endif()
    add_test(NAME matasc-${name}
        COMMAND ${CMAKE_COMMAND}
            -DINTERPRETER=$<TARGET_FILE:${interpreter}>
            -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scripts/${script}${extension}
            "-DARGS=${args}"
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/${TEST_EXPECTED}.out
            -DSTATUS=${TEST_STATUS}
            ${stderr}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/automata)
endfunction()

set(nfa mata-emp-interpreter)
set(nft mata-nft-emp-interpreter)

matasc_test(nfa-operations ${nfa} nfa-operations ARGS ab-star.mata universal.mata
    STDERR "warning: 32:43: hint ':algorithm' of 'nfa:included[?]' is not known")
matasc_test(nft-operations ${nft} nft-operations ARGS a-to-b-b-to-c.mata identity-a.mata)
matasc_test(nft-inputs-rest ${nft} nft-inputs-rest ARGS a-to-b-b-to-c.mata identity-a.mata)
matasc_test(nft-inputs-left-over ${nft} nft-operations
    ARGS a-to-b-b-to-c.mata identity-a.mata identity-a.mata STATUS 2
    STDERR "error: the inputs hold 4 automata, of which the declarations take 3")
# inter, revert, determinize and minimize exist in '.emp' programs only.
matasc_test(nft-pair-operations ${nft} nft-pair-operations EMP ARGS a-to-b-b-to-c.mata)
# The complement covers symbols only another input uses, in both mata backends.
matasc_test(complement-shared-alphabet ${nfa} complement-shared-alphabet ARGS ab-star.mata c.mata)
if (TARGET mata-intv-emp-interpreter)
    matasc_test(intv-complement-shared-alphabet mata-intv-emp-interpreter complement-shared-alphabet
        ARGS ab-star.mata c.mata)
endif()
matasc_test(time-once ${nfa} time-once ARGS ab-star.mata)
matasc_test(time-auto ${nfa} time-auto ARGS ab-star.mata)
matasc_test(param ${nfa} param ARGS --param=label=hello --param=flag=true)
matasc_test(param-missing ${nfa} param ARGS --param=flag=true STATUS 2
    STDERR "error: 3:1: parameter 'label' needs a value")
matasc_test(param-unknown ${nft} param ARGS --param=label=x --param=other=1 STATUS 2
    STDERR "error: --param=other=.*: the script declares no parameter 'other'")
matasc_test(param-not-int ${nfa} param ARGS --param=label=x --param=count=x1 STATUS 2
    STDERR "error: 2:1: --param=count=x1: not an Int")
matasc_test(assert ${nfa} assert STATUS 1 STDERR "^assertion failed at 2:1\n$")
matasc_test(duplicate-label ${nfa} duplicate-label STATUS 2
    STDERR "error: 3:1: the record label 'label' is already printed")
# Rejected before loading: no input is read, so a missing file is no error.
matasc_test(nft-on-nfa ${nfa} nft-on-nfa ARGS missing.mata STATUS 2
    STDERR "error: 3:9: operation 'nft:language-empty[?]' is not supported by this interpreter")
matasc_test(nfa-on-nft ${nft} nfa-on-nft ARGS missing.mata STATUS 2
    STDERR "error: 3:30: operation 'nfa:complement' is not supported by this interpreter")
matasc_test(nft-sort-on-nfa ${nfa} nft-sort-on-nfa ARGS missing.mata STATUS 2
    STDERR "error: 2:18: sort 'Nft' is not supported by this interpreter")
matasc_test(too-few-inputs ${nfa} time-once STATUS 2
    STDERR "error: the script declares 1 input, but 0 are given")
matasc_test(version ${nfa} version STATUS 2
    STDERR "error: 2:14: the script needs Mata Script 0.2.0")
matasc_test(function ${nfa} function STATUS 2
    STDERR "error: 2:1: a portable core script cannot define a function")
matasc_test(unknown-name ${nfa} unknown-name STATUS 2
    STDERR "error: 2:29: unknown name 'missing'")

# The NFT interpreters on the other libraries print the sizes of their own
# form of a transducer (one arc per pair) and the times of their conversion.
if (TARGET openfst-nft-emp-interpreter)
    set(openfst openfst-nft-emp-interpreter)
    matasc_test(openfst-nft-operations ${openfst} nft-operations
        ARGS a-to-b-b-to-c.mata identity-a.mata)
    matasc_test(openfst-lookahead-nft-operations ${openfst} nft-operations
        ARGS --compose=lookahead a-to-b-b-to-c.mata identity-a.mata
        EXPECTED openfst-nft-operations)
    # A lazy composition supports compose and emptiness only.
    matasc_test(openfst-lazy-nft-inputs-rest ${openfst} nft-inputs-rest
        ARGS --compose=lazy a-to-b-b-to-c.mata identity-a.mata)
    matasc_test(openfst-nft-pair-operations ${openfst} nft-pair-operations EMP
        ARGS a-to-b-b-to-c.mata)
endif()
if (TARGET foma-nft-emp-interpreter)
    set(foma foma-nft-emp-interpreter)
    matasc_test(foma-nft-operations ${foma} nft-operations
        ARGS a-to-b-b-to-c.mata identity-a.mata)
    matasc_test(foma-minimal-nft-operations ${foma} nft-operations
        ARGS --minimal=yes a-to-b-b-to-c.mata identity-a.mata
        EXPECTED foma-nft-operations)
    matasc_test(foma-nft-pair-operations ${foma} nft-pair-operations EMP
        ARGS a-to-b-b-to-c.mata)
endif()
