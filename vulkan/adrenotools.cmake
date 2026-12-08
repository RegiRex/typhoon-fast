# Android: libadrenotools, so the Vulkan renderer can load a driver other than the phone's own
# (vkgl.cpp, WIIKIT_VK_DRIVER_*). Included from a game's WIIKIT_EXTRA file; with
# -DWIIKIT_ADRENOTOOLS=<its source> (vulkan/fetch.sh) and only when building for Android.
if(ANDROID AND WIIKIT_ADRENOTOOLS AND TARGET wiikit_hw)
  add_subdirectory(${WIIKIT_ADRENOTOOLS} ${CMAKE_BINARY_DIR}/adrenotools EXCLUDE_FROM_ALL)
  target_link_libraries(wiikit_hw PRIVATE adrenotools)
  target_link_libraries(wiiboot adrenotools)   # wiikit_hw is an object library: link it here too (plain form, as runtime.cmake)
  target_compile_definitions(wiikit_hw PRIVATE WIIKIT_ADRENOTOOLS=1)
  # its hooks are libraries of their own, loaded from the app's library folder
  add_dependencies(wiiboot main_hook file_redirect_hook gsl_alloc_hook)
endif()
