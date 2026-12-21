# set(CMAKE_VERBOSE_MAKEFILE ON)
cmake_minimum_required(VERSION 3.10.2)
# Thanks to https://crascit.com/2015/03/28/enabling-cxx11-in-cmake/
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON) # Don't fall back to an earlier standard if the one declared isn't available
set(CMAKE_CXX_EXTENSIONS OFF)

# Get the build type from the CMAKE_BUILD_TYPE environment variable (that's passed in by Maven), and set this into the
# CMake CMAKE_BUILD_TYPE variable.
if(DEFINED ENV{CMAKE_BUILD_TYPE})
    set(CMAKE_BUILD_TYPE "$ENV{CMAKE_BUILD_TYPE}" CACHE STRING "Build type" FORCE)
    message(STATUS "The CMAKE_BUILD_TYPE is set to $ENV{CMAKE_BUILD_TYPE} via environment variable")
endif()
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
    message(STATUS "CMAKE_BUILD_TYPE not set, defaulting to Release")
endif()
set(CTEST_PARALLEL_LEVEL 1)

# Most (maven-invoked) builds set NOCROSS=true, since an option must be given
# (due to maven cmake plugin inflexibility). We ignore that here. But if CROSS
# is set, it defines a toolchain/SDK and otherwise modifies the build.
#
# If we're doing a cross compilation, set a variable to make it easier to sense.. and also set a convenient
# EMBEDDED variable if we're building for any of the small boards...
if(DEFINED CACHE{CROSS})
    if($CACHE{CROSS} STREQUAL "PICO")
        message(STATUS "Cross-compiling for Raspberry Pi Pico")
        set(PICO ON) # Now sense this for ease with if(PICO) ... endif()
    endif()
else()
    message(STATUS "Not cross-compiling, this is a full desktop build")
endif()

# Weird build problems that resolve on a second build may be caused by setting flags before the project statement
# see https://forums.raspberrypi.com/viewtopic.php?t=336843 - comment by kilograham, Mon, Jul 04. 2022.
# Fix by using add_compile_options() instead.
# Believe this is fixed in this project now.

# Convenience CMake variables, and analogues of them as C++ preprocessor definitions.
if(PICO) # OR TEENSY OR ADAFRUIT_FEATHER .. or whatever
  set(EMBEDDED ON)
  add_compile_options(-DPICO)
  message(STATUS "Setting an embedded build with -DPICO in the CXX flags...")
endif()

# It's either embedded, or desktop.
if(EMBEDDED)
  add_compile_options(-DEMBEDDED)
  message(STATUS "Setting -DEMBEDDED in the CXX flags")
else()
  set(DESKTOP ON)
  add_compile_options(-DDESKTOP)
  message(STATUS "Setting -DDESKTOP in the CXX flags")
endif()

# VERSION is filtered into target/classes/version.cpp by using the maven resources plugin.
add_compile_options(-DDEBUG)
add_compile_options(-DVERSION="${VERSION}")
# These two sections used to attempt release/debug flag setting, but CMake will have its own sensible defaults for
# these.
#if(WIN32)
#    if(${CMAKE_BUILD_TYPE} STREQUAL "Debug")
#        add_compile_options(/Od /Zi)
#    else()
#        add_compile_options(/O2)
#    endif()
#endif(WIN32)
#
#if(UNIX)
#    if(${CMAKE_BUILD_TYPE} STREQUAL "Debug")
#        add_compile_options(-O3 -g)
#    else()
#        add_compile_options(-O3)
#    endif()
#endif(UNIX)

# So you'll either have DESKTOP or EMBEDDED, and then Shared/platformdetection.h will give you
# one of PLATFORM_OSX, PLATFORM_LINUX, PLATFORM_WINDOWS, PLATFORM_PICO.

if(PICO)
  # Picotool problems? Enable this:
  set(PICOTOOL_FORCE_FETCH_FROM_GIT 1)
  include(pico_sdk_import.cmake) # must be before project
  set(PICO_CXX_ENABLE_EXCEPTIONS 1)
endif(PICO)

project(transputer-emulator)

if(PICO)
  pico_sdk_init()
endif(PICO)

########################################################################################################################
# Build googletest & googlemock
# Thanks to https://crascit.com/2015/07/25/cmake-gtest/
# Download and unpack googletest at configure time
if(NOT(EMBEDDED))
  configure_file(CMakeLists.googletest.txt googletest-download/CMakeLists.txt)
  execute_process(COMMAND "${CMAKE_COMMAND}" -G "${CMAKE_GENERATOR}" .
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/googletest-download" )
  execute_process(COMMAND "${CMAKE_COMMAND}" --build .
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/googletest-download" )

  # Prevent GoogleTest from overriding our compiler/linker options
  # when building with Visual Studio
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

  # Add googletest directly to our build. This adds
  # the following targets: gtest, gtest_main, gmock
  # and gmock_main
  add_subdirectory("${CMAKE_BINARY_DIR}/googletest-src"
        "${CMAKE_BINARY_DIR}/googletest-build")

  # The gtest/gmock targets carry header search path
  # dependencies automatically when using CMake 2.8.11 or
  # later. Otherwise we have to add them here ourselves.
  if(CMAKE_VERSION VERSION_LESS 2.8.11)
    include_directories("${gtest_SOURCE_DIR}/include"
            "${gmock_SOURCE_DIR}/include")
  endif()

  # Now simply link your own targets against gtest, gmock,
  # etc. as appropriate

  include(CTest)
  enable_testing()


  ########################################################################################################################
  # Build gsl-lite
  # Thanks to 'As external Git project' at https://github.com/gsl-lite/gsl-lite#as-external-git-project
  # project( use-gsl-lite LANGUAGES CXX )
  # Started using commit 503b14b 15 Aug 2020 since that's the last commit before our last successful build.
  # Upgraded to 335d80d5 - later commits cause problems with __assert.
  # Commit 141a08ca fixes this.
  # Set default ExternalProject root directory and add gsl-lite:
  set( GSL_LITE_URL https://github.com/gsl-lite/gsl-lite.git )

  include( ExternalProject )
  find_package( Git REQUIRED )
  set_directory_properties( PROPERTIES EP_PREFIX ${CMAKE_BINARY_DIR}/gsl-lite-download )
  ExternalProject_Add(
          gsl-extern
          GIT_REPOSITORY ${GSL_LITE_URL}
          GIT_TAG 141a08ca
          TIMEOUT 10
          UPDATE_COMMAND ""
          CONFIGURE_COMMAND ""
          BUILD_COMMAND ""
          INSTALL_COMMAND ""
          LOG_DOWNLOAD ON
  )

  # Provide #include access to gsl-lite as <gsl/gsl-lite.hpp>:
  ExternalProject_Get_Property( gsl-extern SOURCE_DIR )
  set( GSL_LITE_INCLUDE_DIR ${SOURCE_DIR}/include CACHE INTERNAL "Include folder for gsl-lite" )

  add_library( gsl INTERFACE )
  target_include_directories( gsl INTERFACE ${GSL_LITE_INCLUDE_DIR} )

  # Now link your targets with gsl:
  # e.g. target_link_libraries(testfilesystem parachutedev gtest gmock_main gsl)


endif() # NOT(EMBEDDED)

########################################################################################################################

# Knock out the sanitizers for the release
#IF (UNIX AND NOT(PICO))
    # For Linux 6.8.0 you may need to work around thread sanitiser reporting an unexpected memory mapping, by creating
    # /etc/sysctl.d/10-thread-sanitiser.conf containing
    # vm.mmap_rnd_bits=28
    # and rebooting.
#    include(${CMAKE_SOURCE_DIR}/sanitizers.cmake)
    # thread and address sanitizers are available
#    add_sanitizer_support(thread)
#ENDIF (UNIX AND NOT(PICO))

########################################################################################################################

# Build the transputer emulator and related code...
add_subdirectory(target/classes)
add_subdirectory(Shared)

if(PICO)
    add_subdirectory(PicoStdio)
    add_subdirectory(PicoUSBCDC)
    add_subdirectory(Pico)
endif()

add_subdirectory(Emulator)

if(NOT(EMBEDDED))
  add_subdirectory(Tools)
  add_subdirectory(IServer)
  add_subdirectory(EmuServer)
endif()
