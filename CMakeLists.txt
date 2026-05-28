cmake_minimum_required(VERSION 3.20)
project(cpp_limit_order_book LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(lob
  src/order_book.cpp
  src/matching_engine.cpp
)
target_include_directories(lob PUBLIC include)

add_executable(orderbook src/main.cpp)
target_link_libraries(orderbook PRIVATE lob)

enable_testing()
add_executable(lob_tests tests/order_book_tests.cpp)
target_link_libraries(lob_tests PRIVATE lob)
add_test(NAME lob_tests COMMAND lob_tests)
