cmake_minimum_required(VERSION 3.22.1)
project(bluedrift LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Debug APKs would normally compile native code with -O0, far too slow for a game.
# Force optimisation in every build type.
set(CMAKE_CXX_FLAGS_DEBUG "-O2 -g0")
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")

add_library(bluedrift SHARED
    jni_bridge.cpp
    engine.cpp
    renderer.cpp
    shaders.cpp
    procgen.cpp
    gl_util.cpp
    dlog.cpp)

find_library(log-lib log)
target_link_libraries(bluedrift ${log-lib} android EGL GLESv3)
