cmake_minimum_required(VERSION 3.10)
project(translator_sim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SKETCH_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../PocketTranslator)

# Only the drawing code: no WiFi, microphone or speaker in the simulator
add_executable(translator_sim main.cpp ${SKETCH_DIR}/TranslatorUI.cpp)
target_include_directories(translator_sim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake ${SKETCH_DIR})

if(MSVC)
  target_compile_options(translator_sim PRIVATE /W3 /utf-8 /wd4244 /wd4305 /D_CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(translator_sim PRIVATE -Wall -Wextra)
endif()
