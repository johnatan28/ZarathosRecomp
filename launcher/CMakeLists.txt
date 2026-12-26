# Launcher: programa separado, sem o codigo do jogo. Usa so o raylib que o runtime ja compila.
#   GHOSTCOMP_RAYLIB_LIB e GHOSTCOMP_PS2RECOMP_BUILD_DIR vem do CMakeLists.txt da raiz.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(launcher_miolo STATIC src/config.cpp src/abrir.cpp src/disco.cpp src/iso.cpp src/montagem.cpp src/idiomas.cpp src/semjanela.cpp)
target_include_directories(launcher_miolo PUBLIC src)

enable_language(RC)
add_executable(launcher WIN32 src/main.cpp src/telas.cpp src/pintura.cpp src/sistema.cpp recursos.rc)
set_target_properties(launcher PROPERTIES OUTPUT_NAME "ZarathosLauncher" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_include_directories(launcher PRIVATE ${GHOSTCOMP_PS2RECOMP_BUILD_DIR}/_deps/raylib-src/src)
target_link_libraries(launcher PRIVATE launcher_miolo ${GHOSTCOMP_RAYLIB_LIB} opengl32 gdi32 winmm shell32 user32)
file(GLOB LAUNCHER_ARTE CONFIGURE_DEPENDS arte/*.png arte/*.ico fontes/*.ttf)
set_source_files_properties(recursos.rc PROPERTIES OBJECT_DEPENDS "${LAUNCHER_ARTE}") # a arte vai dentro do exe

add_executable(launcher_testes EXCLUDE_FROM_ALL testes/testes.cpp ${GHOSTCOMP_PS2RECOMP_DIR}/ps2xRuntime/src/lib/ps2_pad.cpp)
target_include_directories(launcher_testes PRIVATE ${GHOSTCOMP_PS2RECOMP_DIR}/ps2xRuntime/include ${GHOSTCOMP_PS2RECOMP_BUILD_DIR}/_deps/raylib-src/src)
target_link_libraries(launcher_testes PRIVATE launcher_miolo ${GHOSTCOMP_RAYLIB_LIB} opengl32 gdi32 winmm shell32 user32)

foreach(alvo launcher launcher_miolo launcher_testes)
    target_compile_definitions(${alvo} PRIVATE UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(${alvo} PRIVATE /utf-8 /W3)
    else()
        target_compile_options(${alvo} PRIVATE -Wall -Wextra)
    endif()
endforeach()
if(MSVC)
    set_target_properties(launcher PROPERTIES LINK_FLAGS "/ENTRY:mainCRTStartup") # main, e nao WinMain, num programa sem console
endif()
if(MINGW)
    target_link_options(launcher_testes PRIVATE -municode -static)
    target_link_options(launcher PRIVATE -static)
endif()
