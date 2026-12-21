if(WIN32)
    set(platform_sources namedpipelink.cpp namedpipelink.h commlink.cpp commlink.h)
endif(WIN32)
if(UNIX AND NOT(PICO))
    set(platform_sources fifolink.cpp fifolink.h ttylink.cpp ttylink.h)
endif(UNIX AND NOT(PICO))
if(PICO)
    # Links can throw, perhaps review that.
    set(PICO_CXX_ENABLE_EXCEPTIONS 1)
    set(platform_sources ) # nothing
endif(PICO)
if(EMBEDDED)
    set(non_embedded_sources ) # nothing
else()
    # the library code only needed on desktop (non embedded) builds..
    set(non_embedded_sources stublink.cpp stublink.h tvslink.cpp tvslink.h filesystem.cpp filesystem.h)
endif(EMBEDDED)

message(STATUS "platform_sources: ${platform_sources}")
message(STATUS "non_embedded_sources: ${non_embedded_sources}")

add_library(parachutedev STATIC log.h logbase.h logbase.cpp misc.h misc.cpp hexdump.h hexdump.cpp link.h link.cpp
        systemlink.h systemlink.cpp
        "${platform_sources}"
        linkfactory.h linkfactory.cpp constants.h emuquery.h memloc.h platformdetection.h types.h
        nulllink.cpp nulllink.h
        ringbuffer.h # is templated, so only a header
        asynclink.h sync.h
        gpioasynclink.h gpioasynclink.cpp
        inmemorylink.h inmemorylink.cpp
        "${non_embedded_sources}"
)
# This inclusion of google tests' include path to the production parachutedev library is so that test code can be a
# friend of the gpioasynclink code and test internals correctly without needing to expose them publically.
target_include_directories(parachutedev PRIVATE ${gtest_SOURCE_DIR}/include)

# gpioasynclink is intended for embedded, but am developing it on desktop for now, as it's testable there,
# apart from the actual GPIOTxRxPin. Except on Windows where it doesn't build.
# if gpioasynclink is built for pico, it pulls in some pico SDK:
if(PICO)
    target_link_libraries(parachutedev pico_sync pico_stdlib) # what specifically - pico_stdlib is too wide
endif(PICO)



if(NOT(EMBEDDED))
    add_library(parachutedesktop STATIC logdesktop.cpp)
endif() # NOT EMBEDDED

if(PICO)
#    add_library(parachutepicostdio STATIC logpicostdio.cpp sync.h)
#    target_link_libraries(parachutepicostdio pico_sync pico_stdio)

#    add_library(parachutepicousbcdc STATIC ../PicoUSBCDC/logpicousbcdc.cpp sync.h ../PicoUSBCDC/tusb_config.h ../PicoUSBCDC/cdc_app.cpp ../PicoUSBCDC/usb_descriptors.c ../PicoUSBCDC/picousbseriallink.cpp ../PicoUSBCDC/picousbseriallink.h)
#    target_link_libraries(parachutepicousbcdc pico_sync pico_stdlib pico_unique_id tinyusb_device tinyusb_board)
#    # pico_stdlib needed by tinyusb
#    # Use the submodule of tinyusb in the Raspberry Pi Pico SDK
#    #set(PICO_TINYUSB_PATH ${PICO_SDK_DIR}/lib/tinyusb/src)
#    # Make sure TinyUSB can find tusb_config.h
#    target_include_directories(parachutepicousbcdc PUBLIC ${CMAKE_CURRENT_LIST_DIR}/)
#    #target_include_directories(picolinkadapter PUBLIC ${PICO_TINYUSB_PATH})

endif(PICO)

# gpioasynclink is intended for embedded, but am developing it on desktop for now, as it's testable there,
# apart from the actual GPIOTxRxPin.
# if gpioasynclink is built for pico, it pulls in some pico SDK:
if(PICO)
    target_link_libraries(parachutedev pico_sync pico_stdlib ) # what specifically - pico_stdlib is too wide
endif(PICO)




if(NOT(EMBEDDED))
  add_library(testfixtures STATIC tempfilesfixture.h tempfilesfixture.cpp exceptionfixture.h asynclinkfixture.cpp asynclinkfixture.h)
  # This inclusion of google tests' include path to the testfixtures library is so that test code can be a
  # friend of the gpioasynclink code and test internals correctly without needing to expose them publically.
  target_include_directories(testfixtures PRIVATE ${gtest_SOURCE_DIR}/include)

  target_link_libraries(testfixtures parachutedev)

  add_executable(testtypes testtypes.cpp)
  target_link_libraries(testtypes gtest gmock_main parachutedesktop)
  add_test(NAME testtypes COMMAND testtypes)

  if(UNIX)
      # This test locks up on windows and is preventing the release.
      add_executable(testlink testlink.cpp)
      target_link_libraries(testlink testfixtures parachutedev gtest gmock_main parachutedesktop)
      add_test(NAME testlink COMMAND testlink)
      set_tests_properties(testlink PROPERTIES TIMEOUT 3000)
  endif() # UNIX

  add_executable(testasynclink testasynclink.cpp)
  target_link_libraries(testasynclink testfixtures parachutedev gtest gmock_main parachutedesktop)
  add_test(NAME testasynclink COMMAND testasynclink)

  add_executable(testfilesystem testfilesystem.cpp)
  target_link_libraries(testfilesystem testfixtures parachutedev gtest gmock_main gsl parachutedesktop)
  add_test(NAME testfilesystem COMMAND testfilesystem)

  add_executable(testinmemorylink testinmemorylink.cpp)
  target_link_libraries(testinmemorylink parachutedev gtest gmock_main parachutedesktop)
  add_test(NAME testinmemorylink COMMAND testinmemorylink)

  add_executable(teststublink teststublink.cpp)
  target_link_libraries(teststublink parachutedev gtest gmock_main parachutedesktop)
  add_test(NAME teststublink COMMAND teststublink)

  add_executable(testsystemlink testsystemlink.cpp)
  target_link_libraries(testsystemlink parachutedev gtest gmock_main parachutedesktop)
  add_test(NAME testsystemlink COMMAND testsystemlink)

  add_executable(testmisc testmisc.cpp)
  target_link_libraries(testmisc parachutedev gtest gmock_main parachutedesktop)
  add_test(NAME testmisc COMMAND testmisc)

  add_executable(testcharacterisation testcharacterisation.cpp)
  target_link_libraries(testcharacterisation testfixtures gtest gmock_main parachutedesktop)
  add_test(NAME testcharacterisation COMMAND testcharacterisation)
  
  add_executable(testringbuffer testringbuffer.cpp)
  target_link_libraries(testringbuffer parachutedev gtest gmock_main parachutedesktop)
  add_test(NAME testringbuffer COMMAND testringbuffer)

endif() # NOT EMBEDDED

