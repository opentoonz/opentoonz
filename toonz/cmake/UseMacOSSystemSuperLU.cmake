# Use the package's imported target so the headers, index configuration and
# library come from one installation. This path is opt-in on macOS.
find_package(superlu CONFIG QUIET)
if(NOT TARGET superlu::superlu)
    message(FATAL_ERROR
        "WITH_SYSTEM_SUPERLU requires an installed SuperLU CMake package "
        "(superlu::superlu). Set superlu_DIR to its lib/cmake/superlu directory, "
        "or use -DWITH_SYSTEM_SUPERLU=OFF for bundled SuperLU 4.1.")
endif()

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_LIBRARIES superlu::superlu)
unset(TENTOONZ_SYSTEM_SUPERLU_ABI CACHE)
check_cxx_source_compiles([=[
    extern "C" {
    #include <slu_ddefs.h>
    }
    #include <type_traits>
    #if !defined(SUPERLU_MAJOR_VERSION) || SUPERLU_MAJOR_VERSION < 5 || SUPERLU_MAJOR_VERSION > 7
    #error Unsupported system SuperLU version
    #endif
    static_assert(std::is_same<int_t, int>::value && sizeof(int_t) == 4,
                  "Tentoonz requires 32-bit SuperLU indices");
    int main() {
        SuperMatrix a{}, l{}, u{}, b{};
        superlu_options_t options{};
        SuperLUStat_t stat{};
        GlobalLU_t glu{};
        int etree{}, perm_c{}, perm_r{}, info{};
        set_default_options(&options);
        dgstrf(&options, &a, 1, 1, &etree, nullptr, 0, &perm_c, &perm_r,
               &l, &u, &glu, &stat, &info);
        dgstrs(NOTRANS, &l, &u, &perm_c, &perm_r, &b, &stat, &info);
        return info;
    }
]=] TENTOONZ_SYSTEM_SUPERLU_ABI)
cmake_pop_check_state()
if(NOT TENTOONZ_SYSTEM_SUPERLU_ABI)
    message(FATAL_ERROR
        "Incompatible system SuperLU in '${superlu_DIR}'. Tentoonz requires "
        "SuperLU 5 through 7 with 32-bit indices and the GlobalLU_t dgstrf "
        "signature, linkable for the requested architecture. "
        "Use -DWITH_SYSTEM_SUPERLU=OFF for bundled SuperLU 4.1.")
endif()

set(SUPERLU_LIB superlu::superlu)
# Do not inherit the old FindSuperLU module's cached header directory.
set(SUPERLU_INCLUDE_DIR "")
