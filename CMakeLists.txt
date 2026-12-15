cmake_minimum_required(VERSION 3.15)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(ENABLE_SANITIZERS "Enable ASan and UBSan" ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # build/compile_commands.json

project(BComp LANGUAGES CXX)

file(GLOB_RECURSE SRC CONFIGURE_DEPENDS "src/*.cpp")

add_executable(b ${SRC})

target_include_directories(b PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)

if(MSVC)
  target_compile_options(b PRIVATE /W4 /nologo)
else()
#   if (WIN32)
#     target_compile_options(b PRIVATE -static-libgcc -static-libstdc++)
#   endif()
  target_compile_options(b PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function -Werror=return-type -Wno-unused-parameter)
endif()

if(ENABLE_SANITIZERS AND (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU") AND NOT WIN32)
  target_compile_options(b PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -g
  )
  target_link_options(b PRIVATE
    -fsanitize=address,undefined
  )
endif()
