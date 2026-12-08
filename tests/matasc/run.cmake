# Runs one Mata Script test: cmake -DINTERPRETER=… -DSCRIPT=… -DARGS=a|b
# -DEXPECTED=file.out -DSTATUS=n [-DSTDERR=regex] -P run.cmake, in the
# directory of the automata. The standard output must equal EXPECTED, in which
# '<label>: <time>' stands for any number of seconds of the record <label>.
if (ARGS)
    string(REPLACE "|" ";" ARGS "${ARGS}")
endif()
execute_process(
    COMMAND "${INTERPRETER}" "${SCRIPT}" ${ARGS}
    OUTPUT_VARIABLE actual
    ERROR_VARIABLE errors
    RESULT_VARIABLE status)

file(READ "${EXPECTED}" expected)
string(REGEX MATCHALL "[^\n]*: <time>" timed "${expected}")
foreach (record IN LISTS timed)
    string(REGEX REPLACE ": <time>$" "" label "${record}")
    string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" pattern "${label}")
    string(REGEX REPLACE "(^|\n)${pattern}: [0-9][0-9.e+-]*\n" "\\1${label}: <time>\n"
           actual "${actual}")
endforeach()

set(failed FALSE)
if (NOT status EQUAL STATUS)
    message(SEND_ERROR "exit status ${status}, expected ${STATUS}")
    set(failed TRUE)
endif()
if (NOT actual STREQUAL expected)
    message(SEND_ERROR "standard output:\n${actual}\nexpected:\n${expected}")
    set(failed TRUE)
endif()
if (DEFINED STDERR AND NOT errors MATCHES "${STDERR}")
    message(SEND_ERROR "standard error does not match '${STDERR}':\n${errors}")
    set(failed TRUE)
endif()
if (failed)
    message(FATAL_ERROR "${SCRIPT} failed")
endif()
