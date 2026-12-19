target_sources(wiiboot PRIVATE ${CMAKE_CURRENT_LIST_DIR}/pandora.cpp)
include(${CMAKE_CURRENT_LIST_DIR}/../vulkan/adrenotools.cmake)
# the shader tour (PANDORA_TOUR): the runner every game can use
target_sources(wiiboot PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../tour/tour.cpp)
target_include_directories(wiiboot PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../tour)
