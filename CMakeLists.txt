cmake_minimum_required(VERSION 4.2)
project(OffsetMaker LANGUAGES NONE)
# Machine locations come from CMakeUserPresets.json; the repository carries no defaults.
set(NIFSKOPE_SOURCE_DIR "" CACHE PATH "Read-only NifSkope source (nifskope-cli checkout)")
set(QT_BIN "" CACHE PATH "MSYS2 UCRT64 bin folder holding qmake6 and mingw32-make")
set(ROCK_SOURCE_DIR "" CACHE PATH "Read-only ROCK checkout whose grab headers Offset Maker compiles")
set(FRIK_SOURCE_DIR "" CACHE PATH "Read-only upstream FRIK checkout, the authored hand rig authority")
foreach(required IN ITEMS NIFSKOPE_SOURCE_DIR QT_BIN ROCK_SOURCE_DIR FRIK_SOURCE_DIR)
  if(NOT ${required})
    message(FATAL_ERROR "Set ${required} in CMakeUserPresets.json")
  endif()
endforeach()
# The MSYS2 kit keeps its shell tools in <msys root>/usr/bin, two levels above the UCRT64 bin folder.
get_filename_component(MSYS_USR_BIN "${QT_BIN}/../../usr/bin" ABSOLUTE)
set(STAGED "${CMAKE_BINARY_DIR}/nifskope-src")
set(DIST "${CMAKE_BINARY_DIR}/dist/OffsetMaker")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(MAKE_DIRECTORY "${CMAKE_SOURCE_DIR}/local/tmp")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/prepare_build.py" "${NIFSKOPE_SOURCE_DIR}" "${STAGED}" "${CMAKE_SOURCE_DIR}" "${ROCK_SOURCE_DIR}" "${FRIK_SOURCE_DIR}" COMMAND_ERROR_IS_FATAL ANY)
file(GLOB app_sources CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.cpp" "${CMAKE_SOURCE_DIR}/src/*.h")
add_custom_target(OffsetMaker ALL
  COMMAND "${CMAKE_COMMAND}" -E env "PATH=${QT_BIN}\;${MSYS_USR_BIN}\;$ENV{PATH}" "TEMP=${CMAKE_SOURCE_DIR}/local/tmp" "TMP=${CMAKE_SOURCE_DIR}/local/tmp" "${QT_BIN}/qmake6.exe" "${STAGED}/NifSkope.pro" "CONFIG+=release"
  COMMAND "${CMAKE_COMMAND}" -E env "PATH=${QT_BIN}\;${MSYS_USR_BIN}\;$ENV{PATH}" "TEMP=${CMAKE_SOURCE_DIR}/local/tmp" "TMP=${CMAKE_SOURCE_DIR}/local/tmp" "${QT_BIN}/mingw32-make.exe" -s -j2
  COMMAND "${CMAKE_COMMAND}" -DSTAGE_SOURCE=${STAGED}/release -DSTAGE_DESTINATION=${DIST} -P "${CMAKE_SOURCE_DIR}/cmake/Stage.cmake"
  DEPENDS ${app_sources} WORKING_DIRECTORY "${STAGED}" VERBATIM)
