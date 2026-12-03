# SDL3 for the Android build. SDL's own package file looks for a C compiler to
# find out the processor, and the recompiled game's project is C++ only.
add_library(SDL3::SDL3 SHARED IMPORTED)
set_target_properties(SDL3::SDL3 PROPERTIES
    IMPORTED_LOCATION "${SDL3_ANDROID}/lib/arm64-v8a/libSDL3.so"
    INTERFACE_INCLUDE_DIRECTORIES "${SDL3_ANDROID}/include")
set(SDL3_FOUND TRUE)
