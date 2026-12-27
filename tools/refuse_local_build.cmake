# A clone that names a build machine (git config dse.buildHost) is not built here. The copy that
# tools/run_on_build_host.sh makes on that machine has no `.git`, so it is configured as usual.
execute_process(COMMAND git config --get dse.buildHost WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
  OUTPUT_VARIABLE dse_build_host OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(dse_build_host)
  message(FATAL_ERROR
    "This clone names a build machine (git config dse.buildHost): build on that server, not here. "
    "Use 'make <target>' or 'tools/run_on_build_host.sh <command>', which copy the tree there.")
endif()
