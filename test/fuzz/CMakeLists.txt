# Feeds broken files to the code that reads wallpapers, looking for crashes and memory errors.
# Builds only that code, so it needs none of the engine's libraries:
#
#   cmake -S test/fuzz -B build/fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ && ninja -C build/fuzz
#   mkdir -p build/fuzz/found
#   build/fuzz/texture -dict=test/fuzz/magic.dict -max_total_time=60 build/fuzz/found test/fuzz/seeds/texture
cmake_minimum_required(VERSION 3.28)
project(lovely-fuzz CXX)

set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
find_package(glm REQUIRED)

add_compile_options(-std=gnu++26 -g -O1 -Wno-narrowing -fsanitize=fuzzer-no-link,address,undefined
    -fno-sanitize-recover=undefined -D_GLIBCXX_ASSERTIONS)
include_directories("${root}/src" "${root}/src/External/json/include" "${root}/src/External/stb")

add_library(readers STATIC
    "${root}/src/WallpaperEngine/Data/Parsers/PackageParser.cpp"
    "${root}/src/WallpaperEngine/Data/Parsers/PictureParser.cpp"
    "${root}/src/WallpaperEngine/Data/Parsers/TextureParser.cpp"
    "${root}/src/WallpaperEngine/Data/Utils/BinaryReader.cpp"
    "${root}/src/WallpaperEngine/FileSystem/Adapters/Package.cpp"
    "${root}/src/WallpaperEngine/Logging/Log.cpp"
    "${root}/src/WallpaperEngine/Render/Objects/PuppetModel.cpp"
    "${root}/src/WallpaperEngine/Render/Objects/PuppetRope.cpp"
    "${root}/src/WallpaperEngine/Render/Objects/PuppetSpatial.cpp"
    "${root}/src/WallpaperEngine/Render/Objects/PuppetSurface.cpp")
target_link_libraries(readers PUBLIC glm::glm lz4)

foreach(reader package texture model picture)
    add_executable(${reader} ${reader}.cpp)
    target_link_libraries(${reader} PRIVATE readers)
    target_link_options(${reader} PRIVATE -fsanitize=fuzzer,address,undefined)
endforeach()
