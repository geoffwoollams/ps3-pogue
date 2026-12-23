# Stands in for libraries that RPCS3 links and ps3-pogue leaves out: wolfSSL (GPL-3.0 or later) and
# protobuf (with Abseil, Apache-2.0). RPCS3 uses them for its online service alone, which says here that it can't be reached.
# Without wolfSSL, curl is of no use to it either.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(made ${CMAKE_CURRENT_BINARY_DIR}/made)
file(MAKE_DIRECTORY ${made}/generated)
set(messages ${CMAKE_SOURCE_DIR}/rpcs3/Emu/NP/generated/np2_structs.proto)
execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/messages.py ${messages}
    OUTPUT_FILE ${made}/generated/np2_structs.pb.h COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${messages} messages.py)
add_library(3rdparty_standins INTERFACE)
target_include_directories(3rdparty_standins SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include ${made})
foreach(name protobuf wolfssl libcurl)
    add_library(3rdparty::${name} ALIAS 3rdparty_standins)
endforeach()
