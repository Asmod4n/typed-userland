cmake_minimum_required(VERSION 3.28)
project(typed-userland VERSION 0.1.0 LANGUAGES CXX)

set(LIGHTNING_CBOR_DIR "" CACHE PATH "A checkout of lightning-cbor, branch dev")
set(ORIGINAL_TOOLS_DIR "/usr/bin" CACHE PATH "The folder of the GNU tools that run without the switch")

set(ORIGINAL_ADMIN_TOOLS_DIR "/usr/sbin" CACHE PATH "The second folder, for a tool that the first one does not have")

set(SYSTEM_ROOT "" CACHE PATH "A folder with a copy of /sys, /proc/modules, pci.ids and usb.ids in the place of the real ones")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
# lightning-cbor uses it where it is there. Here a name of a file or of a device needs the check always.
find_package(simdutf REQUIRED)
# `where` reads its condition with it. The archive, so that no other tool waits for a library at its start.
find_library(SQLITE_ARCHIVE libsqlite3.a REQUIRED)
find_path(SQLITE_HEADERS sqlite3.h REQUIRED)
add_subdirectory(${LIGHTNING_CBOR_DIR} lightning-cbor EXCLUDE_FROM_ALL)

add_library(platform STATIC src/platform.cpp)
target_compile_definitions(platform PRIVATE ORIGINAL_TOOLS_DIR="${ORIGINAL_TOOLS_DIR}"
                                            ORIGINAL_ADMIN_TOOLS_DIR="${ORIGINAL_ADMIN_TOOLS_DIR}")
set(SECRETS_FILE "${CMAKE_CURRENT_BINARY_DIR}/secrets.cbor" CACHE PATH "The list of the secrets, which an own package can bring")
set(TOOLS cut df du env find head id ls printenv ps show shuf sort stat tac tail uname tuql uniq values wc where who
          date free git lsmod lsof lspci lsusb ss uptime vmstat)
list(TRANSFORM TOOLS REPLACE "(.+)" "src/\\1.cpp" OUTPUT_VARIABLE SOURCES)
# These read SYSTEM_ROOT, and the tests have a program of their own with another one.
set(SOURCES_WITH_THE_ROOT src/lsmod.cpp src/lspci.cpp src/lsusb.cpp)
list(REMOVE_ITEM SOURCES ${SOURCES_WITH_THE_ROOT})
# One file does the work of several names.
list(APPEND SOURCES src/completion.cpp src/digest.cpp src/foreign.cpp src/formats.cpp src/from_json.cpp src/record.cpp src/source.cpp src/sql.cpp src/words.cpp)
list(APPEND TOOLS b2sum md5sum sha1sum sha224sum sha256sum sha384sum sha512sum
                  findmnt ip journalctl lsblk lscpu systemctl top)
add_library(common OBJECT src/main.cpp src/secrets.cpp ${SOURCES})
target_compile_definitions(common PRIVATE PROGRAM_NAME="${PROJECT_NAME}" SECRETS_FILE="${SECRETS_FILE}")
target_link_libraries(common PUBLIC platform lightning-cbor::cbor simdutf::simdutf ${SQLITE_ARCHIVE} m)
# One file for each record, so that each one has the compiler for itself: src/format.cpp says why.
foreach(record error file usage mount process membership login system variable count_of_records count_of_a_file time
               memory load digest commit change socket activity kernel_module pci_device usb_device open_file
               line_of_a_text rules_of_a_program)
    add_library(format-${record} OBJECT src/format.cpp)
    target_compile_definitions(format-${record} PRIVATE RECORD=${record})
    target_link_libraries(format-${record} PRIVATE lightning-cbor::cbor simdutf::simdutf)
    target_link_libraries(common PUBLIC $<TARGET_OBJECTS:format-${record}>)
    add_dependencies(common format-${record})
    list(APPEND FORMATS format-${record})
endforeach()
target_include_directories(common SYSTEM PRIVATE ${SQLITE_HEADERS})
set(PROGRAM_FOR_THE_TESTS ${PROJECT_NAME}-with-test-system)
add_executable(${PROJECT_NAME} ${SOURCES_WITH_THE_ROOT})
add_executable(${PROGRAM_FOR_THE_TESTS} ${SOURCES_WITH_THE_ROOT})
target_compile_definitions(${PROJECT_NAME} PRIVATE SYSTEM_ROOT="${SYSTEM_ROOT}")
target_compile_definitions(${PROGRAM_FOR_THE_TESTS} PRIVATE SYSTEM_ROOT="${CMAKE_CURRENT_BINARY_DIR}/test-system")
target_link_libraries(${PROJECT_NAME} PRIVATE common)
target_link_libraries(${PROGRAM_FOR_THE_TESTS} PRIVATE common)
foreach(tool ${TOOLS})
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
                       COMMAND ${CMAKE_COMMAND} -E create_symlink ${PROJECT_NAME} $<TARGET_FILE_DIR:${PROJECT_NAME}>/${tool})
endforeach()
foreach(target platform common ${FORMATS} ${PROJECT_NAME} ${PROGRAM_FOR_THE_TESTS})
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
                                             -Wold-style-cast -Wuseless-cast -Werror)
endforeach()

# The tools make CBOR of the list themselves: the last program of the pipe only writes the file.
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/secrets.cbor
                   COMMAND sh -c "$<TARGET_FILE:${PROJECT_NAME}> uniq < ${CMAKE_CURRENT_SOURCE_DIR}/data/secrets.edn | cat > ${CMAKE_CURRENT_BINARY_DIR}/secrets.cbor"
                   DEPENDS ${PROJECT_NAME} data/secrets.edn VERBATIM)
add_custom_target(list-of-the-secrets ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/secrets.cbor)

enable_testing()
# Each old command and its typed tool on the same things. Both tests write the copy of a system, so they do not run together.
add_test(NAME same COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/same.py ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME tools COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/test/run.sh ${CMAKE_CURRENT_BINARY_DIR} ${PROJECT_NAME})
set_tests_properties(same tools PROPERTIES RESOURCE_LOCK test-system)
