cmake_minimum_required(VERSION 3.13)
project(magGBA C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)
# The core's 32-bit clocks wrap and are compared by subtracting, which needs signed overflow to wrap:
# GCC 16 otherwise drops those comparisons and games hang 128 seconds in (ratherDashing's 3DS port).
add_compile_options(-fwrapv)
# Android: libraries aligned for 16 KB memory pages, which Android 15 devices with them need to load
# them; they load on 4 KB devices as before.
if(ANDROID)
	add_link_options(-Wl,-z,max-page-size=16384)
	# Thread-local variables are emulated on Android before 10 (API 29), which has no native ones. The
	# core library's link-time optimisation compiles in the linker, which the compiler driver only
	# tells to emulate them when it links with -flto, so it's told here.
	add_link_options(-Wl,-plugin-opt=-emulated-tls)
endif()

set(CORE_SOURCES
	src/bios-image.c
	src/bus.c
	src/cheats.c
	src/gba.c
	src/memory.c
	src/state.c
	src/timing.c
	src/audio/audio.c
	src/audio/audio-thread.c
	src/audio/psg.c
	src/cart/actionreplay.c
	src/cart/fcd.c
	src/cart/cart.c
	src/cart/ereader.c
	src/cart/gpio.c
	src/cart/overrides.c
	src/cart/savedata.c
	src/cpu/arm.c
	src/cpu/decode.c
	src/cpu/step.c
	src/cpu/lean.c
	src/io/dma.c
	src/io/io.c
	src/io/rfu.c
	src/io/sio.c
	src/io/timer.c
	src/video/render-thread.c
	src/video/render.c
	src/video/video.c
)

option(MAGGBA_JIT "Build the recompiler, where there is a backend for the CPU" ON)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
	list(APPEND CORE_SOURCES src/video/render-x86.c)
	set(BACKEND src/cpu/x64/backend.c)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
	list(APPEND CORE_SOURCES src/video/render-neon.c)
	set(BACKEND src/cpu/a64/backend.c)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm")
	list(APPEND CORE_SOURCES src/video/render-neon.c)
	set(BACKEND src/cpu/a32/backend.c)
	# C as Thumb-2: about a tenth smaller, so more of it stays in a small in-order core's instruction
	# cache. Races in two games with busy interrupt handlers ran 4% and 7% faster on an RG353M's
	# Cortex-A55 in 32-bit. Compiled code stays ARM. ARMv6 (the 3DS) has only the first Thumb, which
	# would be slower, so it is left as it is.
	include(CheckCSourceCompiles)
	check_c_source_compiles("#if !defined(__ARM_ARCH) || __ARM_ARCH < 7 || __ARM_ARCH_PROFILE == 'M'
#error not ARMv7-A or later
#endif
int main(void) { return 0; }" MAGGBA_THUMB2)
	if(MAGGBA_THUMB2)
		add_compile_options($<$<COMPILE_LANGUAGE:C>:-mthumb>)
	endif()
endif()
if(MAGGBA_JIT AND BACKEND)
	list(APPEND CORE_SOURCES src/cpu/jit.c ${BACKEND})
else()
	message(STATUS "No recompiler: every instruction runs on the exact CPU")
	list(APPEND CORE_SOURCES src/cpu/nojit.c)
endif()

add_library(maggba STATIC ${CORE_SOURCES})
find_package(Threads REQUIRED)
target_link_libraries(maggba PUBLIC Threads::Threads)
# Whatever a distribution's toolchain asks for, the core needs the loop vectorizer
target_compile_options(maggba PRIVATE -O3)
# The core is small: let the compiler inline across its files
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo)
if(ipo)
	set_property(TARGET maggba PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()
target_include_directories(maggba PUBLIC src)

# magGB, the Game Boy and Game Boy Color
file(GLOB MAGGB_SOURCES src/gb/*.c)
add_library(maggb STATIC ${MAGGB_SOURCES})
set_target_properties(maggb PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(maggb PRIVATE -O3)
if(ipo)
	set_property(TARGET maggb PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()
target_include_directories(maggb PUBLIC src/gb)

# magGB's SIMD drawing against its plain loop
add_executable(gbsimd EXCLUDE_FROM_ALL tests/gbsimd.c)
target_link_libraries(gbsimd maggb)

# Runs a Game Boy test ROM and reports what it says
add_executable(gbrun EXCLUDE_FROM_ALL tests/gbrun.c)
target_link_libraries(gbrun maggb)
# Compares magGB's pictures with another core's, run as a black box through libretro
add_executable(gbcmp EXCLUDE_FROM_ALL tests/gbcmp.c)
target_link_libraries(gbcmp maggb ${CMAKE_DL_LIBS} m)

# The table-driven CPU against the exact one, an instruction at a time
add_executable(leancmp EXCLUDE_FROM_ALL tests/leancmp.c)
target_link_libraries(leancmp maggba m pthread z)

# Differential tests against mGBA: -DMGBA_DIR=<mGBA source tree> -DMGBA_LIB=<libmgba.a built with -DCOLOR_16_BIT>,
# from a tree with tests/mgba-oracle.patch applied (flash saves complete instantly, as in magGBA)
if(MGBA_DIR AND MGBA_LIB)
	add_library(oracle-mgba STATIC tests/oracle-mgba.c)
	target_include_directories(oracle-mgba PRIVATE ${MGBA_DIR}/include ${MGBA_DIR}/src ${MGBA_BUILD_INCLUDE})
	# Must match how libmgba was built, or its structures won't line up
	target_compile_definitions(oracle-mgba PRIVATE BUILD_STATIC ENABLE_DIRECTORIES ENABLE_VFS ENABLE_VFS_FD
		HAVE_LOCALTIME_R HAVE_STRDUP HAVE_STRLCPY HAVE_STRNDUP M_CORE_GB M_CORE_GBA USE_PTHREADS _GNU_SOURCE COLOR_16_BIT)
	add_executable(cpufuzz tests/cpufuzz.c tests/oracle-maggba.c)
	target_link_libraries(cpufuzz maggba oracle-mgba ${MGBA_LIB} m pthread z)

	add_library(game-mgba STATIC tests/game-mgba.c)
	target_include_directories(game-mgba PRIVATE ${MGBA_DIR}/include ${MGBA_DIR}/src ${MGBA_BUILD_INCLUDE})
	target_compile_definitions(game-mgba PRIVATE BUILD_STATIC ENABLE_DIRECTORIES ENABLE_VFS ENABLE_VFS_FD
		HAVE_LOCALTIME_R HAVE_STRDUP HAVE_STRLCPY HAVE_STRNDUP M_CORE_GB M_CORE_GBA USE_PTHREADS _GNU_SOURCE COLOR_16_BIT)
	add_executable(gamecmp tests/gamecmp.c tests/game-maggba.c tests/game-ref.c tests/ref.c tests/mgba-state.c)
	target_link_libraries(gamecmp maggba game-mgba ${MGBA_LIB} m pthread z)
	add_executable(bench tests/bench.c tests/game-maggba.c tests/game-ref.c tests/ref.c tests/mgba-state.c)
	target_link_libraries(bench maggba game-mgba ${MGBA_LIB} m pthread z)
endif()

# The libretro core
# RetroArch's archive reading (libretro/deps), for player 2's game in a .zip or .7z.
file(GLOB_RECURSE ARCHIVE_SOURCES libretro/deps/libretro-common/*.c libretro/deps/7zip/*.c libretro/deps/zlib/*.c)
add_library(retro-archive STATIC ${ARCHIVE_SOURCES})
target_include_directories(retro-archive PUBLIC libretro/deps/libretro-common/include libretro/deps/zlib PRIVATE libretro/deps)
target_compile_definitions(retro-archive PRIVATE HAVE_ZLIB HAVE_7ZIP HAVE_UNISTD_H)
target_compile_options(retro-archive PRIVATE -w -O2)
set_target_properties(retro-archive PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(LIBRETRO_SOURCES libretro/libretro.c libretro/clock.c libretro/lcd.c libretro/options.c libretro/saves.c libretro/dolphin.c libretro/link.c libretro/games.c libretro/cht.c libretro/gbacheats.c libretro/savefiles.c libretro/patch.c libretro/dmg07.c libretro/ereader.c libretro/printer.c libretro/printout.c libretro/workers.c libretro/gb-maggb.c
	libretro/megaduck/laptop.c libretro/megaduck/megaduck_laptop.c libretro/megaduck/megaduck_laptop_init.c libretro/megaduck/megaduck_laptop_keyboard.c
	libretro/megaduck/megaduck_laptop_printer.c libretro/megaduck/megaduck_laptop_rtc.c libretro/megaduck/megaduck_laptop_speech.c
	libretro/megaduck/megaduck_laptop_buffer_receive.c libretro/megaduck/megaduck_laptop_buffer_send.c)
add_library(maggba_libretro SHARED ${LIBRETRO_SOURCES})
# RetroArch for Android lists cores by the _android ending.
if(ANDROID)
	set_target_properties(maggba_libretro PROPERTIES OUTPUT_NAME maggba_libretro_android)
endif()
target_link_libraries(maggba_libretro maggba maggb retro-archive m)
# A toolchain file may leave C++ without an optimisation level
target_compile_options(maggba_libretro PRIVATE -O2)
set_target_properties(maggba_libretro PROPERTIES PREFIX "")
if(APPLE)
	# macOS ld64 uses *.exp files instead of GNU version scripts
	target_link_options(maggba_libretro PRIVATE -Wl,-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/libretro/link.exp)
else()
	target_link_options(maggba_libretro PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/libretro/link.T -Wl,--no-undefined)
endif()

# Generated ROM/patch fixtures exercise the public loading API, including in-memory frontends.
if(UNIX AND NOT ANDROID)
	add_executable(patchload EXCLUDE_FROM_ALL tests/patchload.c)
	target_include_directories(patchload PRIVATE libretro)
	target_link_libraries(patchload maggba_libretro z)
	# Trigger fast-forward modes, shared L3 toggle ownership and linked control labels.
	add_executable(fastforward EXCLUDE_FROM_ALL tests/fastforward.c)
	target_include_directories(fastforward PRIVATE libretro)
	target_link_libraries(fastforward maggba_libretro)
endif()

# maggba, the standalone app: Magulators' (magulators/app) with the core linked in, named by
# app.cmake, with the Game Boy screens' LCD effects and netplay rules from app/.
option(MAGGBA_SDL "Build maggba, the standalone SDL2 app" OFF)
if(MAGGBA_SDL)
	add_subdirectory(magulators)
	file(GLOB HOOK_SOURCES app/*.c)
	magulators_app(maggba-sdl DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES ${LIBRETRO_SOURCES} ${HOOK_SOURCES} INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS maggba maggb ARCHIVE retro-archive)
endif()

# gbsync: magGB against SameBoy, an instruction at a time: -DSAMEBOY_DIR=<SameBoy source tree>
if(SAMEBOY_DIR)
	file(GLOB SAMEBOY_SOURCES ${SAMEBOY_DIR}/Core/*.c)
	add_library(sameboy-oracle STATIC EXCLUDE_FROM_ALL ${SAMEBOY_SOURCES} tests/gbsync-sameboy.c)
	target_include_directories(sameboy-oracle PRIVATE ${SAMEBOY_DIR})
	target_compile_definitions(sameboy-oracle PRIVATE GB_INTERNAL _GNU_SOURCE GB_VERSION="1.0.4")
	target_compile_options(sameboy-oracle PRIVATE -w)
	add_executable(gbsync EXCLUDE_FROM_ALL tests/gbsync.c)
	target_link_libraries(gbsync maggb sameboy-oracle m)
endif()
