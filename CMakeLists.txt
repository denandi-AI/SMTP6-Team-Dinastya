cmake_minimum_required(VERSION 3.18)
project(SMTP6 LANGUAGES CXX)
find_package(CURL REQUIRED)
add_executable(SMTP6 main.cpp)
target_compile_features(SMTP6 PRIVATE cxx_std_17)
target_link_libraries(SMTP6 PRIVATE CURL::libcurl)
if(MSVC)
  target_compile_options(SMTP6 PRIVATE /utf-8 /W4)
endif()
configure_file(example.txt example.txt COPYONLY)
add_custom_command(TARGET SMTP6 POST_BUILD COMMAND
  ${CMAKE_COMMAND} -E copy_if_different
  ${CMAKE_CURRENT_SOURCE_DIR}/example.txt $<TARGET_FILE_DIR:SMTP6>)
