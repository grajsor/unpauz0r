# Writes OUTPUT, a header with the commit that SOURCE_DIR is at. Run at each build, but only touches
# the file if the commit has changed, so that nothing is rebuilt otherwise. Never fails: without git,
# or in a copy of the source without its history, the commit is "unknown".
set(commit "unknown")
# Not inside some other repository that this folder happens to be in.
if(GIT AND EXISTS "${SOURCE_DIR}/.git")
    set(ENV{GIT_OPTIONAL_LOCKS} 0)
    execute_process(COMMAND "${GIT}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE failed OUTPUT_VARIABLE hash
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT failed AND hash MATCHES "^[0-9a-f]+$")
        set(commit "${hash}")
        execute_process(COMMAND "${GIT}" status --porcelain --untracked-files=no
            WORKING_DIRECTORY "${SOURCE_DIR}" OUTPUT_VARIABLE changes ERROR_QUIET)
        if(changes)
            string(APPEND commit " with changes")
        endif()
    endif()
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT "#define GZ_GIT_COMMIT L\"@commit@\"\n" @ONLY)
