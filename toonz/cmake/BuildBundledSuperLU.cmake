# Build the checked-in, patched SuperLU 4.1 with the same toolchain and target
# architecture as the application. Do not link the old Intel-only archive.
set(_superlu_src "${SDKROOT}/superlu/SuperLU_4.1/SRC")

# The application's double-precision solver does not use the dgsisx driver,
# its dldperm wrapper, or the separately licensed MC64 routines.
set(_superlu_sources
    lsame.c
    xerbla.c
    dlacon.c
    dlamch.c
    superlu_timer.c
    util.c
    memory.c
    get_perm_c.c
    mmd.c
    sp_coletree.c
    sp_preorder.c
    sp_ienv.c
    relax_snode.c
    heap_relax_snode.c
    colamd.c
    ilu_relax_snode.c
    ilu_heap_relax_snode.c
    mark_relax.c
    qselect.c
    dgssv.c
    dgssvx.c
    dsp_blas2.c
    dsp_blas3.c
    dgscon.c
    dlangs.c
    dgsequ.c
    dlaqgs.c
    dpivotgrowth.c
    dgsrfs.c
    dgstrf.c
    dgstrs.c
    dcopy_to_ucol.c
    dsnode_dfs.c
    dsnode_bmod.c
    dpanel_dfs.c
    dpanel_bmod.c
    dreadhb.c
    dreadrb.c
    dreadtriple.c
    dcolumn_dfs.c
    dcolumn_bmod.c
    dpivotL.c
    dpruneL.c
    dmemory.c
    dutil.c
    dmyblas2.c
    dgsitrf.c
    ilu_ddrop_row.c
    ilu_dsnode_dfs.c
    ilu_dcolumn_dfs.c
    ilu_dpanel_dfs.c
    ilu_dcopy_to_ucol.c
    ilu_dpivotL.c
    ddiagonal.c
)
set(_superlu_files)
foreach(_file IN LISTS _superlu_sources)
    list(APPEND _superlu_files "${_superlu_src}/${_file}")
endforeach()
add_library(tentoonz_superlu STATIC ${_superlu_files})
set_target_properties(tentoonz_superlu PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED YES
    POSITION_INDEPENDENT_CODE ON
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/superlu"
)
target_compile_definitions(tentoonz_superlu PRIVATE Add_ USE_VENDOR_BLAS PRNTlevel=0)
target_include_directories(tentoonz_superlu SYSTEM PUBLIC "${_superlu_src}")
# Supply explicit declarations for the old source's Fortran BLAS calls.
target_compile_options(tentoonz_superlu PRIVATE
    -include "${CMAKE_CURRENT_LIST_DIR}/superlu_blas_compat.h"
)
# The upstream makefile deliberately compiles these routines without optimization.
set_source_files_properties(
    "${_superlu_src}/dlamch.c"
    "${_superlu_src}/superlu_timer.c"
    PROPERTIES COMPILE_FLAGS "-O0"
)
find_library(_superlu_accelerate Accelerate)
if(NOT _superlu_accelerate)
    message(FATAL_ERROR "Accelerate is required for bundled SuperLU on macOS")
endif()
target_link_libraries(tentoonz_superlu PUBLIC "${_superlu_accelerate}")

set(SUPERLU_INCLUDE_DIR "${_superlu_src}")
set(SUPERLU_LIB tentoonz_superlu)
message(STATUS "Building patched SuperLU 4.1 from ${SUPERLU_INCLUDE_DIR}")

find_package(Threads REQUIRED)
add_executable(superlu_smoke EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_LIST_DIR}/tests/superlu_smoke.c"
)
set_target_properties(superlu_smoke PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED YES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/superlu"
)
target_link_libraries(superlu_smoke PRIVATE tentoonz_superlu Threads::Threads)
unset(_superlu_sources)
unset(_superlu_files)
unset(_file)
unset(_superlu_src)
