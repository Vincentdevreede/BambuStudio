# Applied as an extra PATCH_COMMAND for Boost, in its source folder. Can be run more than once.
#
# Boost.Locale puts include/boost/locale.hpp in a source group below include/boost/locale. Recent versions of CMake
# refuse that, because the file is next to that folder and not in it.
set(_file "libs/locale/CMakeLists.txt")
file(READ "${_file}" _text)
string(REPLACE "source_group(TREE \"\${CMAKE_CURRENT_SOURCE_DIR}/include/boost/locale\"" "source_group(TREE \"\${CMAKE_CURRENT_SOURCE_DIR}/include/boost\"" _fixed "${_text}")
if (NOT _fixed STREQUAL _text)
    file(WRITE "${_file}" "${_fixed}")
    message(STATUS "Boost.Locale: source group fixed")
endif ()
