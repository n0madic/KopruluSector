# The native build (plan phase S, ADR 0012): the native core (C99 in the common subset of C and C++, ADR 0008) as the
# simulation kp_sim and the interface kp_ui over it (ADR 0023), the presentation kp_present, the headless application (kp_app_data, kp_app_net, kp_app_flow), the command-line tools (kp_replay,
# kp_bench, kp_oracle), the C test runner kp_test (tests/c) and, with KP_APP, the product (kp_app over
# SDL 3.4 with kp_gfx; tools/product.sh builds it for each platform).
#
#   cmake -S . -B build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/cmake
#   cmake -S . -B build/cmake-asan -G Ninja -DKP_SANITIZE=ON && cmake --build build/cmake-asan
#   emcmake cmake -S . -B build/cmake-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/cmake-wasm
#     (kp_test.js and kp_oracle.js under node, the host's files through NODERAWFS)
#   tools/fuzz.sh   (build/cmake-fuzz: -DKP_SANITIZE=ON -DKP_FUZZ=ON with an LLVM clang, libFuzzer's targets; ADR 0022)
# The project's warnings are errors with -DKP_WERROR=ON, which every CI build passes; off by default.
cmake_minimum_required(VERSION 3.20)
project(KopruluSector C CXX)

option(KP_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(KP_TSAN "Build with ThreadSanitizer: the network's pump thread and lookups (kp_netplay.h; tools/ci.sh's full mode runs test_flow's and test_snet's network tests)" OFF)
option(KP_NARROW_CHECKS "Check every store into a narrowed state field (kp_game.h; on with KP_SANITIZE)" OFF)
option(KP_CXX_CHECK "Check the C sources as C++11 (they stay in the common subset of C and C++, ADR 0008)" ON)
option(KP_APP "Build the product: kp_app over SDL 3.4 and SDL3_mixer, kp_gfx (plan phase S, stage S5)" OFF)
option(KP_TOOLS "Build the tools and the C suites" ON)
option(KP_FUZZ "Build libFuzzer's targets fuzz_rep, fuzz_chk, fuzz_save, fuzz_commands, fuzz_turns, fuzz_udp, fuzz_snet, fuzz_lobby, fuzz_transfer, fuzz_game, fuzz_watch (clang with libFuzzer, with KP_SANITIZE; tools/fuzz.sh, ADR 0022)" OFF)
option(KP_ASTC "Build the phones' HD sets in ASTC (kp_convert, kp_hd_phone) over the Arm ASTC encoder (tools/toolchain/fetch.sh astc; ADR 0013)" OFF)
option(KP_WEB_FETCH_CORE "The web page fetches the repack's core and the groups' sizes from beside itself as it starts, so that the build holds no data (the release's player, tools/release.sh web; ADR 0030); off: the core is preloaded into the page's data (tools/product.sh web)" OFF)
# off by default: a newer compiler's new warning, a false positive among them, then stops no user's build
option(KP_WERROR "Make the project's warnings errors (every CI build: tools/ci.sh, tools/fuzz.sh, .github/workflows/ci.yml)" OFF)

option(KP_LTO "Link-time optimization (ThinLTO with clang) of a Release build of the tools and the suites" ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# The tools and the suites run the simulation for hours a CI run: linked whole, bench_200 steps take 5 % fewer cycles
# (kp_bench, 2026-11-27), with every scenario's CRCs the same. Not the product (its step is a tenth of a millisecond),
# nor the sanitizers' or the web's builds.
if(KP_LTO AND KP_TOOLS AND NOT KP_APP AND NOT KP_SANITIZE AND NOT KP_TSAN AND NOT EMSCRIPTEN
	AND CMAKE_BUILD_TYPE STREQUAL "Release")
	include(CheckIPOSupported)
	check_ipo_supported(RESULT KP_IPO OUTPUT KP_IPO_WHY LANGUAGES C CXX)
	if(KP_IPO)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
		# ThinLTO's cache: a link optimizes again only the modules a change touched (without it a one-line change
		# relinked kp_convert in 14 s, the tools in 10 s each). Apple's linker and LLVM's lld (whichever links: the flag
		# is tried, CMAKE_C_COMPILER_LINKER_ID being CMake 3.29's); GCC's LTO has none.
		set(KP_LTO_CACHE ${CMAKE_BINARY_DIR}/lto-cache)
		if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND APPLE)
			add_link_options(-Wl,-cache_path_lto,${KP_LTO_CACHE})
		elseif(CMAKE_C_COMPILER_ID MATCHES "Clang")
			include(CheckLinkerFlag)
			check_linker_flag(C "LINKER:--thinlto-cache-dir=${KP_LTO_CACHE}" KP_LTO_CACHE_DIR)
			if(KP_LTO_CACHE_DIR)
				add_link_options(LINKER:--thinlto-cache-dir=${KP_LTO_CACHE})
			endif()
		endif()
	else()
		message(STATUS "KP_LTO: no link-time optimization (${KP_IPO_WHY})")
	endif()
endif()

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(KP_WARNINGS -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
	# GCC's guesses about snprintf truncation (the messages are cut on purpose) and its stricter float conversions
	list(APPEND KP_WARNINGS -Wno-format-truncation)
endif()
if(KP_WERROR)
	list(APPEND KP_WARNINGS -Werror)
endif()
# The project's warnings on a target; CXX: its sources join the C++11 check (KP_CXX_CHECK) too, as a part of their own.
function(kp_target name)
	target_compile_options(${name} PRIVATE ${KP_WARNINGS})
	if("CXX" IN_LIST ARGN)
		get_target_property(sources ${name} SOURCES)
		set_property(GLOBAL APPEND PROPERTY KP_CXX_TARGETS ${name})
		set_property(GLOBAL PROPERTY KP_CXX_SOURCES_${name} ${sources})
	endif()
endfunction()

set(KP_CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_core)
set(KP_TOOLS_DIR ${KP_CORE_DIR}/tools)
set(KP_TESTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/c)

if(KP_SANITIZE)
	set(KP_SANITIZE_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
	# C and C++ only: kp_vpx's NASM sources (x86-64) take none of them
	set(KP_SANITIZE_COMPILE ${KP_SANITIZE_FLAGS} -g)
	if(CMAKE_BUILD_TYPE STREQUAL "Release")
		list(APPEND KP_SANITIZE_COMPILE -O1)
	endif()
	add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:${KP_SANITIZE_COMPILE}>")
	add_link_options(${KP_SANITIZE_FLAGS})
endif()
# The narrowed fields' stores checked (kp_game.h's kp_to_i8 .. kp_to_u32): with the sanitizers, or on its own
if(KP_SANITIZE OR KP_NARROW_CHECKS)
	add_compile_definitions(KP_NARROW_CHECKS)
endif()
if(KP_TSAN)
	if(KP_SANITIZE)
		message(FATAL_ERROR "KP_TSAN and KP_SANITIZE do not combine (ThreadSanitizer runs alone)")
	endif()
	set(KP_TSAN_FLAGS -fsanitize=thread -fno-omit-frame-pointer)
	add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:${KP_TSAN_FLAGS};-g;-O1>")
	add_link_options(${KP_TSAN_FLAGS})
endif()
if(KP_FUZZ)
	if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT KP_SANITIZE OR NOT KP_TOOLS)
		message(FATAL_ERROR "KP_FUZZ needs clang with libFuzzer (LLVM's, not Apple's), KP_SANITIZE and KP_TOOLS")
	endif()
	# libFuzzer's coverage of everything the targets run; the targets link libFuzzer's main (-fsanitize=fuzzer)
	add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fsanitize=fuzzer-no-link>")
endif()

# One main-thread stack everywhere, macOS's and Linux's 8 MB. The wasm builds set theirs: the suites under node prove the
# core on the stack the product's page gives it (a wasm stack overflow corrupts memory silently). Windows gives 2 MB
# (mingw; MSVC 1 MB), less than the suites need (test_session's two KpProfiles, 1.26 MB each, ___chkstk_ms under Wine).
set(KP_STACK_BYTES 8388608)
set(KP_WASM_STACK -sSTACK_SIZE=${KP_STACK_BYTES})
if(WIN32)
	if(MSVC)
		add_link_options(/STACK:${KP_STACK_BYTES})
	else()
		add_link_options(-Wl,--stack,${KP_STACK_BYTES})
	endif()
endif()

if(EMSCRIPTEN AND KP_APP)
	set(KP_TOOLS OFF) # the product's page; the node build of the tools is its own configuration
endif()
if(EMSCRIPTEN AND KP_TOOLS)
	set(KP_CXX_CHECK OFF)
	# Node with the host's file system (the repository's generated data and goldens), a heap that grows with the games.
	set(KP_NODE_LINK -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 ${KP_WASM_STACK} -sEXIT_RUNTIME=1 -sENVIRONMENT=node)
	add_link_options(${KP_NODE_LINK})
endif()

# --- kp_sim: the simulation (kp_core/game) and the tables of defs/ in C (kp_core/defs: tools/defs_c.py, ADR 0018) ---
# It does not see kp_core/ui: an include of the interface from the simulation fails to compile (ADR 0023).
file(GLOB KP_SIM_SOURCES CONFIGURE_DEPENDS ${KP_CORE_DIR}/game/*.c ${KP_CORE_DIR}/defs/*.c)
add_library(kp_sim STATIC ${KP_SIM_SOURCES})
kp_target(kp_sim CXX)
# The simulation's two float sites (kp_strength.c, kp_formation.c; tools/boundaries.sh keeps <math.h> to them) stay
# correctly rounded on every compiler: no fused multiply-add where a target has one (clang contracts a * b + c by
# default, and arm64 has the instruction). MSVC contracts only under /fp:contract.
target_compile_options(kp_sim PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-ffp-contract=off>)
target_include_directories(kp_sim PUBLIC ${KP_CORE_DIR}/game ${KP_CORE_DIR}/defs)
if(NOT WIN32)
	target_link_libraries(kp_sim PUBLIC m)
endif()

# --- kp_ui: the interface rules over the simulation (kp_core/ui: the dialogs, the console, the menus, the portraits'
# movies, the fog's view) ---
file(GLOB KP_UI_SOURCES CONFIGURE_DEPENDS ${KP_CORE_DIR}/ui/*.c)
add_library(kp_ui STATIC ${KP_UI_SOURCES})
kp_target(kp_ui CXX)
# A string of the game's tables is no printf format (kp_ui_format): one given to printf is a warning here
target_compile_options(kp_ui PRIVATE -Wformat-nonliteral)
target_include_directories(kp_ui PUBLIC ${KP_CORE_DIR}/ui)
target_link_libraries(kp_ui PUBLIC kp_sim)

# --- kp_present: the presentation in plain C (no SDL, no GL; plan phase S, stage S2) ---
set(KP_PRESENT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_present)
# stb_truetype (third_party/README.md) for the vector text: its own library, without the project's warnings
add_library(kp_stb STATIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb/kp_stb_truetype.c)
target_include_directories(kp_stb PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
if(NOT MSVC)
	target_compile_options(kp_stb PRIVATE -w)
endif()
# The host's encoders, kp_convert's (ADR 0019): libvpx's VP9 encoder in kp_vpx and libvorbis's in kp_vorbis; only where
# the host's tools are built (not the product's page, nor a phone's cross build)
if(KP_TOOLS AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
	set(KP_ENCODERS_DEFAULT ON)
else()
	set(KP_ENCODERS_DEFAULT OFF)
endif()
option(KP_ENCODERS "Build the VP9 and Vorbis encoders and kp_convert (ADR 0019)" ${KP_ENCODERS_DEFAULT})
# libvpx's VP8 and VP9 decoders (and with KP_ENCODERS VP9's encoder) and nestegg (tools/toolchain/fetch.sh vpx): the
# cinematics (ADR 0015), Remastered's WebM (ADR 0018)
include(${CMAKE_CURRENT_SOURCE_DIR}/third_party/vpx/kp_vpx.cmake)
if(KP_ENCODERS)
	include(${CMAKE_CURRENT_SOURCE_DIR}/third_party/vorbis/kp_vorbis.cmake)
endif()
# The readers of the original data (ADR 0018): StormLib, CascLib, zlib, bzip2 (tools/toolchain/fetch.sh data), and
# kp_casc_c, CascLib for C (src/kp_app/kp_casc.cpp)
include(${CMAKE_CURRENT_SOURCE_DIR}/third_party/data/kp_data.cmake)
add_library(kp_casc_c STATIC ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_app/kp_casc.cpp)
kp_target(kp_casc_c)
target_include_directories(kp_casc_c PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_app)
target_link_libraries(kp_casc_c PRIVATE kp_casc)
file(GLOB KP_PRESENT_SOURCES CONFIGURE_DEPENDS ${KP_PRESENT_DIR}/*.c)
add_library(kp_present STATIC ${KP_PRESENT_SOURCES})
kp_target(kp_present CXX)
target_include_directories(kp_present PUBLIC ${KP_PRESENT_DIR})
target_link_libraries(kp_present PUBLIC kp_ui PRIVATE kp_stb)

# --- kp_gfx_passes: kp_gfx's passes and shaders over its narrow backend (kp_gfx_internal.h; no SDL, no GL), and the
# SDL_GPU backend's shaders generated from them (kp_gfx_gpu_gen, ADR 0028): kp_gfx implements the backend over GL and
# SDL_GPU, the C suites record it ---
set(KP_GFX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_gfx)
add_library(kp_gfx_passes STATIC ${KP_GFX_DIR}/kp_gfx_passes.c ${KP_GFX_DIR}/kp_gfx_shaders.c
	${KP_GFX_DIR}/kp_gfx_gpu_glsl.c ${KP_GFX_DIR}/kp_gfx_gpu_shaders.c)
kp_target(kp_gfx_passes)
target_include_directories(kp_gfx_passes PUBLIC ${KP_GFX_DIR})
target_link_libraries(kp_gfx_passes PUBLIC kp_present)
if(EMSCRIPTEN OR ANDROID OR IOS) # GL alone draws there (ADR 0028): the generated metallibs (Metal's stages) left out
	target_compile_definitions(kp_gfx_passes PUBLIC KP_GFX_NO_METALLIB)
endif()

# --- the product's headless part (S2), three libraries in layers since 2026-11-27, each over the ones before it; a
# source of src/kp_app belongs to one of them, and tools/boundaries.sh checks that none includes a later layer's
# header ---
#   kp_app_data: the original data (MPQ, CASC, SCR and the repack: kp_res, ADR 0018), the catalog and the languages, the
#     cinematics' files, the replay file and the command record (kp_convert needs no more)
#   kp_app_net: the network (Storm's layer and its UDP provider, the LAN game list, the network game and its saves, the
#     multiplayer screens' network, the viewers, the map transfer; ADR 0026, 0027)
#   kp_app_flow: the product's flow (the session, the console, the seats and the turn hub, the scripts, the screens and
#     the games, the flow's files)
set(KP_APP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_app)
set(KP_APP_DATA_MODULES cine data hd_scr hd_ui_scr install locale map_class mpq record rep res res_scr scr webm)
set(KP_APP_NET_MODULES net net_lan net_sock net_thread netgame netplay netsave netui snet snp_udp transfer watch)
set(KP_APP_FLOW_MODULES flow flow_files hub hud map_preview script script_flow seats session touch turns)
file(GLOB KP_APP_SOURCES CONFIGURE_DEPENDS ${KP_APP_DIR}/*.c)
foreach(layer DATA NET FLOW)
	set(KP_APP_${layer}_SOURCES)
	foreach(m ${KP_APP_${layer}_MODULES})
		list(APPEND KP_APP_${layer}_SOURCES ${KP_APP_DIR}/kp_${m}.c)
		list(REMOVE_ITEM KP_APP_SOURCES ${KP_APP_DIR}/kp_${m}.c)
	endforeach()
endforeach()
if(KP_APP_SOURCES)
	message(FATAL_ERROR "src/kp_app: in no layer's list (KP_APP_DATA_MODULES, KP_APP_NET_MODULES, KP_APP_FLOW_MODULES): ${KP_APP_SOURCES}")
endif()
add_library(kp_app_data STATIC ${KP_APP_DATA_SOURCES})
add_library(kp_app_net STATIC ${KP_APP_NET_SOURCES})
add_library(kp_app_flow STATIC ${KP_APP_FLOW_SOURCES})
foreach(lib kp_app_data kp_app_net kp_app_flow)
	kp_target(${lib} CXX)
	target_include_directories(${lib} PUBLIC ${KP_APP_DIR})
endforeach()
# the HD interface's console tiles crossfaded as written, no fused multiply-adds: the converter's texels (ADR 0019, C6)
set_source_files_properties(${KP_APP_DIR}/kp_hd_ui_scr.c PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
# kp_res (ADR 0018); the video decoders (kp_cine.c, kp_webm.c)
target_link_libraries(kp_app_data PUBLIC kp_present kp_storm kp_casc_c kp_vpx kp_nestegg kp_zlib) # zlib: kp_res_scr's SBIN
target_link_libraries(kp_app_net PUBLIC kp_app_data)
if(WIN32)
	target_link_libraries(kp_app_net PUBLIC ws2_32) # kp_net_sock's Winsock
endif()
if(NOT EMSCRIPTEN) # the web build has no threads (no SharedArrayBuffer) and resolves no name
	find_package(Threads REQUIRED)
	target_link_libraries(kp_app_net PUBLIC Threads::Threads) # kp_net_sock's lookup of a host's name, the pump thread
endif()
target_link_libraries(kp_app_flow PUBLIC kp_app_net)

# --- kp_json: the tools' JSON (the oracle's goldens, kp_convert's scenario specs) ---
if(KP_TOOLS OR KP_ENCODERS)
	add_library(kp_json STATIC ${KP_TOOLS_DIR}/kp_json.c)
	kp_target(kp_json CXX)
	target_include_directories(kp_json PUBLIC ${KP_TOOLS_DIR})
endif()

# --- kp_convert: the repack and the rest of the converted data, in C on every desktop (ADR 0019); with KP_ENCODERS,
# which a desktop's product build turns on as well (tools/product.sh) ---
if(KP_ENCODERS)
	set(KP_CONVERT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_convert)
	file(GLOB KP_CONVERT_SOURCES CONFIGURE_DEPENDS ${KP_CONVERT_DIR}/*.c)
	list(REMOVE_ITEM KP_CONVERT_SOURCES ${KP_CONVERT_DIR}/kp_convert.c)
	add_library(kp_convert_lib STATIC ${KP_CONVERT_SOURCES})
	kp_target(kp_convert_lib CXX)
	# the icons' resampling rounded as written, no fused multiply-adds: the same pixels on every desktop
	# and the HD interface's placement measures (kp_hd_ui_table.c) added up as written
	set_source_files_properties(${KP_CONVERT_DIR}/kp_icon.c ${KP_CONVERT_DIR}/kp_hd_ui_table.c PROPERTIES COMPILE_OPTIONS
		-ffp-contract=off)
	target_include_directories(kp_convert_lib PUBLIC ${KP_CONVERT_DIR})
	find_package(Threads REQUIRED) # the encoders' workers
	target_link_libraries(kp_convert_lib PUBLIC kp_app_data kp_json kp_vorbis kp_minizip kp_uecc Threads::Threads)
	if(WIN32)
		target_link_libraries(kp_convert_lib PUBLIC ws2_32) # kp_serve's Winsock
	endif()
	if(KP_ASTC) # the phones' HD sets in ASTC (kp_hd_transcode.c; ADR 0013), the Arm encoder
		include(${CMAKE_CURRENT_SOURCE_DIR}/third_party/astcenc/kp_astcenc.cmake)
		target_compile_definitions(kp_convert_lib PUBLIC KP_ASTC=1)
		target_include_directories(kp_convert_lib SYSTEM PUBLIC ${KP_ASTC_DIR})
		target_link_libraries(kp_convert_lib PUBLIC kp_astcenc)
		set(KP_CXX_ASTC_INCLUDE -DKP_ASTC=1 -isystem ${KP_ASTC_DIR}) # the C++ check sees the encoder's half too
	endif()
	add_executable(kp_convert ${KP_CONVERT_DIR}/kp_convert.c)
	kp_target(kp_convert CXX)
	target_link_libraries(kp_convert PRIVATE kp_convert_lib)
	set_target_properties(kp_convert PROPERTIES LINKER_LANGUAGE CXX) # kp_casc_c's C++
	if(MINGW) # one file to copy beside the game: libstdc++, libgcc and winpthread linked in
		target_link_options(kp_convert PRIVATE -static)
	endif()
	# the C++ check sees the encoders' halves (kp_convert, test_encoders) too
	get_target_property(KP_VORBIS_INCLUDES kp_vorbis INTERFACE_INCLUDE_DIRECTORIES)
	set(KP_CXX_ENCODERS_INCLUDE -DKP_ENCODERS=1 -I${KP_CONVERT_DIR} -isystem ${KP_MINIZIP_DIR} -isystem ${KP_UECC_DIR})
	foreach(dir ${KP_VORBIS_INCLUDES})
		list(APPEND KP_CXX_ENCODERS_INCLUDE -isystem ${dir})
	endforeach()
endif()

if(KP_TOOLS)
# --- the oracle library: replays, goldens, the native games of the oracles, the campaign chains, the interface's
# replays (src/kp_core/tools/kp_runner.h, kp_oracle.h) ---
set(KP_ORACLE_SOURCES
	${KP_TOOLS_DIR}/kp_runner.c
	${KP_TOOLS_DIR}/kp_oracle.c
	${KP_TOOLS_DIR}/kp_oracle_net.c
	${KP_TOOLS_DIR}/kp_oracle_ui.c)
add_library(kp_oracle_lib STATIC ${KP_ORACLE_SOURCES})
kp_target(kp_oracle_lib CXX)
target_include_directories(kp_oracle_lib PUBLIC ${KP_TOOLS_DIR})
target_link_libraries(kp_oracle_lib PUBLIC kp_ui kp_present kp_app_flow kp_json) # kp_data: the original data the tools play from

# --- the tools ---
foreach(tool kp_replay kp_bench)
	add_executable(${tool} ${KP_TOOLS_DIR}/${tool}.c)
	kp_target(${tool} CXX)
	target_link_libraries(${tool} PRIVATE kp_oracle_lib)
endforeach()
if(KP_ENCODERS) # its codecs are kp_convert's (kp_hd_transcode.c)
	add_executable(kp_hd_phone ${KP_TOOLS_DIR}/kp_hd_phone.c)
	kp_target(kp_hd_phone CXX)
	target_link_libraries(kp_hd_phone PRIVATE kp_convert_lib)
	set_target_properties(kp_hd_phone PROPERTIES LINKER_LANGUAGE CXX)
endif()
add_executable(kp_oracle ${KP_TOOLS_DIR}/kp_oracle_main.c ${KP_TOOLS_DIR}/kp_oracle_cli_ui.c)
kp_target(kp_oracle CXX)
target_link_libraries(kp_oracle PRIVATE kp_oracle_lib)
if(NOT WIN32 AND NOT EMSCRIPTEN) # the SDL_GPU backend's shaders (ADR 0028): glslang, SPIRV-Cross and Xcode's metal run here
	add_executable(kp_gfx_gpu_gen ${KP_GFX_DIR}/tools/kp_gfx_gpu_gen.c)
	kp_target(kp_gfx_gpu_gen)
	target_link_libraries(kp_gfx_gpu_gen PRIVATE kp_gfx_passes)
endif()

# --- the fuzz targets' entries (tests/c/kp_fuzz.c): test_fuzz's kept inputs, kp_fuzz_seeds, libFuzzer's targets ---
add_library(kp_fuzz_lib STATIC ${KP_TESTS_DIR}/kp_fuzz.c ${KP_TESTS_DIR}/kp_fuzz_net.c ${KP_TESTS_DIR}/kp_fuzz_lobby.c
	${KP_TESTS_DIR}/kp_fuzz_game.c ${KP_TESTS_DIR}/kp_net_world.c ${KP_TESTS_DIR}/kp_net_lobby.c)
kp_target(kp_fuzz_lib CXX)
target_include_directories(kp_fuzz_lib PUBLIC ${KP_TESTS_DIR})
target_link_libraries(kp_fuzz_lib PUBLIC kp_oracle_lib)
add_executable(kp_fuzz_seeds ${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/kp_fuzz_seeds.c)
kp_target(kp_fuzz_seeds CXX)
target_link_libraries(kp_fuzz_seeds PRIVATE kp_fuzz_lib)
if(KP_FUZZ)
	foreach(target rep chk save commands turns udp snet lobby transfer game watch)
		string(TOUPPER ${target} upper)
		add_executable(fuzz_${target} ${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/kp_fuzz_main.c)
		kp_target(fuzz_${target})
		target_compile_definitions(fuzz_${target} PRIVATE KP_FUZZ_TARGET=KP_FUZZ_${upper})
		target_link_libraries(fuzz_${target} PRIVATE kp_fuzz_lib)
		target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer)
	endforeach()
endif()

# --- kp_test: the C suites (tests/c) ---
file(GLOB KP_TEST_SOURCES CONFIGURE_DEPENDS ${KP_TESTS_DIR}/*.c)
list(REMOVE_ITEM KP_TEST_SOURCES ${KP_TESTS_DIR}/kp_fuzz.c ${KP_TESTS_DIR}/kp_fuzz_net.c ${KP_TESTS_DIR}/kp_fuzz_lobby.c
	${KP_TESTS_DIR}/kp_fuzz_game.c ${KP_TESTS_DIR}/kp_net_world.c ${KP_TESTS_DIR}/kp_net_lobby.c)
add_executable(kp_test ${KP_TEST_SOURCES})
kp_target(kp_test CXX)
target_include_directories(kp_test PRIVATE ${KP_TESTS_DIR})
# kp_oracle_lib through kp_fuzz_lib (named twice, Apple's linker warns), kp_app_flow and the layers under it (zlib
# for test_original's PNGs too) through the oracle's
target_link_libraries(kp_test PRIVATE kp_fuzz_lib kp_gfx_passes)
if(KP_ENCODERS) # test_encoders, test_convert: kp_vpx is the build with VP9's encoder then
	target_compile_definitions(kp_test PRIVATE KP_ENCODERS=1)
	target_link_libraries(kp_test PRIVATE kp_convert_lib)
endif()

endif()

# --- the C++11 check of everything above: a stamp per part of at most KP_CXX_PART sources of one target, so that the
# parts run side by side and a source's change checks its part again (one run over all of them took 11 s on one core,
# redone on any change) ---
if(KP_CXX_CHECK AND KP_TOOLS)
	file(GLOB KP_CXX_HEADERS CONFIGURE_DEPENDS ${KP_CORE_DIR}/game/*.h ${KP_CORE_DIR}/ui/*.h ${KP_CORE_DIR}/defs/*.h ${KP_PRESENT_DIR}/*.h ${KP_APP_DIR}/*.h ${KP_TOOLS_DIR}/*.h
		${KP_TESTS_DIR}/*.h ${KP_GFX_DIR}/kp_gfx.h ${KP_GFX_DIR}/kp_gfx_internal.h ${CMAKE_CURRENT_SOURCE_DIR}/src/kp_convert/*.h)
	set(KP_CXX_PART 16)
	set(KP_CXX_HOST_DEFS "")
	if(APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		# libstdc++'s <cstdlib> wants quick_exit, which macOS's <stdlib.h> hides from a file that defines _POSIX_C_SOURCE
		set(KP_CXX_HOST_DEFS -D_DARWIN_C_SOURCE=) # empty, as the files that define it themselves
	endif()
	set(KP_CXX_STAMPS "")
	get_property(KP_CXX_TARGETS GLOBAL PROPERTY KP_CXX_TARGETS)
	foreach(target ${KP_CXX_TARGETS})
		get_property(sources GLOBAL PROPERTY KP_CXX_SOURCES_${target})
		list(FILTER sources INCLUDE REGEX "\\.(c|cpp)$")
		list(LENGTH sources count)
		set(first 0)
		set(part 0)
		while(first LESS count)
			math(EXPR remaining "${count} - ${first}")
			if(remaining GREATER KP_CXX_PART)
				set(remaining ${KP_CXX_PART})
			endif()
			list(SUBLIST sources ${first} ${remaining} part_sources)
			set(stamp ${CMAKE_BINARY_DIR}/kp_cxx_check/${target}-${part}.stamp)
			add_custom_command(OUTPUT ${stamp}
				COMMAND ${CMAKE_CXX_COMPILER} -std=c++11 -fsyntax-only -x c++ ${KP_WARNINGS} -DKP_CPP_CHECK ${KP_CXX_HOST_DEFS}
					-I${KP_CORE_DIR}/game -I${KP_CORE_DIR}/ui -I${KP_CORE_DIR}/defs -I${KP_PRESENT_DIR} -I${KP_APP_DIR} -I${KP_TOOLS_DIR} -I${KP_TESTS_DIR} -I${KP_GFX_DIR}
					-I${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb -isystem ${KP_STORM_DIR}/src -isystem ${KP_ZLIB_DIR} -isystem ${KP_VPX_DIR} -isystem ${KP_NESTEGG_DIR}/include ${KP_CXX_ASTC_INCLUDE} ${KP_CXX_ENCODERS_INCLUDE} ${part_sources}
				COMMAND ${CMAKE_COMMAND} -E touch ${stamp}
				DEPENDS ${part_sources} ${KP_CXX_HEADERS}
				COMMENT "Checking ${target}'s sources as C++11 (part ${part})"
				VERBATIM)
			list(APPEND KP_CXX_STAMPS ${stamp})
			math(EXPR first "${first} + ${remaining}")
			math(EXPR part "${part} + 1")
		endwhile()
	endforeach()
	file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/kp_cxx_check) # Ninja makes an output's folder, Make does not
	add_custom_target(kp_cxx_check ALL DEPENDS ${KP_CXX_STAMPS})
endif()

# --- the product: kp_gfx and kp_app over SDL 3.4.18 and SDL3_mixer 3.2.4 (tools/toolchain/fetch.sh) ---
if(KP_APP)
	set(KP_SDL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/toolchain/sdl/SDL3-3.4.18)
	set(KP_SDL_MIXER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/toolchain/sdl/SDL3_mixer-3.2.4)
	# SDL3 static; on Android a shared libSDL3.so, which SDLActivity loads before libmain.so
	if(ANDROID)
		set(SDL_SHARED ON CACHE BOOL "" FORCE)
		set(SDL_STATIC OFF CACHE BOOL "" FORCE)
		set(KP_SDL_TARGET SDL3::SDL3-shared)
	else()
		set(SDL_SHARED OFF CACHE BOOL "" FORCE)
		set(SDL_STATIC ON CACHE BOOL "" FORCE)
		set(KP_SDL_TARGET SDL3::SDL3-static)
	endif()
	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	if(EMSCRIPTEN)
		set(CMAKE_C_EXTENSIONS ON) # EM_ASM needs gnu99 (SDL's sources and the product's)
	endif()
	add_subdirectory(${KP_SDL_DIR} sdl EXCLUDE_FROM_ALL)
	# SDL3_mixer with the two decoders the game uses: WAV and Ogg Vorbis through the bundled stb_vorbis
	set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
	set(SDLMIXER_VENDORED OFF CACHE BOOL "" FORCE)
	set(SDLMIXER_SAMPLES OFF CACHE BOOL "" FORCE)
	set(SDLMIXER_TESTS OFF CACHE BOOL "" FORCE)
	foreach(off AIFF VOC AU FLAC GME MOD MP3 MIDI OPUS VORBIS_VORBISFILE VORBIS_TREMOR WAVPACK)
		set(SDLMIXER_${off} OFF CACHE BOOL "" FORCE)
	endforeach()
	set(SDLMIXER_WAVE ON CACHE BOOL "" FORCE)
	set(SDLMIXER_VORBIS_STB ON CACHE BOOL "" FORCE)
	add_subdirectory(${KP_SDL_MIXER_DIR} sdl_mixer EXCLUDE_FROM_ALL)

	# objects, not an archive: kp_gfx_passes calls the backend (kp_gb_*), which the app never names, so GNU ld would
	# leave kp_gfx_backend.c out of an archive scanned before kp_gfx_passes
	add_library(kp_gfx OBJECT ${KP_GFX_DIR}/kp_gfx_backend.c ${KP_GFX_DIR}/kp_gfx_gl.c ${KP_GFX_DIR}/kp_gl.c)
	kp_target(kp_gfx)
	target_link_libraries(kp_gfx PUBLIC kp_gfx_passes ${KP_SDL_TARGET})
	if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS) # the SDL_GPU backend on the desktops only (ADR 0028): Metal, Vulkan
		target_sources(kp_gfx PRIVATE ${KP_GFX_DIR}/kp_gfx_gpu.c)
		target_compile_definitions(kp_gfx PUBLIC KP_GFX_GPU)
	endif()

	file(GLOB KP_APP_SOURCES CONFIGURE_DEPENDS ${KP_APP_DIR}/sdl/*.c)
	# the vector fonts (SIL OFL, third_party/fonts) as C arrays inside the program, the last place read_vector_fonts looks
	# (kp_fonts.h; ADR 0029): a release build carries no data/ folder
	set(KP_EMBED_FONTS exo2/Exo2.ttf michroma/Michroma-Regular.ttf) # KP_DATA_VECTOR_FONT_FILES' second members
	set(KP_FONTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts)
	set(KP_FONTS_C ${CMAKE_CURRENT_BINARY_DIR}/kp_fonts.c)
	set(KP_EMBED_FONT_FILES "")
	foreach(font ${KP_EMBED_FONTS})
		list(APPEND KP_EMBED_FONT_FILES ${KP_FONTS_DIR}/${font})
	endforeach()
	add_custom_command(OUTPUT ${KP_FONTS_C}
		COMMAND ${CMAKE_COMMAND} -DOUT=${KP_FONTS_C} -DDIR=${KP_FONTS_DIR} "-DFONTS=${KP_EMBED_FONTS}"
			-P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fonts.cmake
		DEPENDS ${KP_EMBED_FONT_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fonts.cmake
		COMMENT "Embedding the vector fonts" VERBATIM)
	list(APPEND KP_APP_SOURCES ${KP_FONTS_C})
	if(IOS) # the document picker that chooses the repack's folder (ADR 0031): Objective-C, with ARC
		enable_language(OBJC)
		set(KP_IOS_FOLDER ${KP_APP_DIR}/ios/kp_app_folder.m)
		set_source_files_properties(${KP_IOS_FOLDER} PROPERTIES COMPILE_OPTIONS -fobjc-arc)
		list(APPEND KP_APP_SOURCES ${KP_IOS_FOLDER})
	endif()
	if(ANDROID)
		add_library(main SHARED ${KP_APP_SOURCES}) # SDL's Java activity loads libmain.so
		set(KP_APP_TARGET main)
	else()
		set(KP_APP_RESOURCE_FILES "")
		if(WIN32 AND KP_APP_ICON) # the icon (converter's generated/icon/icon.ico) as the executable's resource 1, which SDL gives its window class
			enable_language(RC)
			file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/koprulu.rc "1 ICON \"${KP_APP_ICON}\"\n")
			set(KP_APP_RESOURCE_FILES ${CMAKE_CURRENT_BINARY_DIR}/koprulu.rc)
			set_source_files_properties(${KP_APP_RESOURCE_FILES} PROPERTIES OBJECT_DEPENDS ${KP_APP_ICON})
		endif()
		add_executable(koprulu ${KP_APP_SOURCES} ${KP_APP_RESOURCE_FILES})
		set(KP_APP_TARGET koprulu)
	endif()
	kp_target(${KP_APP_TARGET})
	target_include_directories(${KP_APP_TARGET} PRIVATE ${KP_APP_DIR}/sdl)
	# the application's version and identifier (SDL's metadata, the iOS bundle's)
	set(KP_APP_VERSION 0.1 CACHE STRING "The application's version (SDL's metadata, the bundles' Info.plist): tools/release.sh passes the release's")
	set(KP_APP_ID com.koprulusector.game)
	target_compile_definitions(${KP_APP_TARGET} PRIVATE KP_APP_VERSION="${KP_APP_VERSION}" KP_APP_ID="${KP_APP_ID}")
	target_link_libraries(${KP_APP_TARGET} PRIVATE kp_app_flow kp_gfx SDL3_mixer::SDL3_mixer-static ${KP_SDL_TARGET})
	if(EMSCRIPTEN)
		# the page's shell with the build's choices written in: whether it fetches its core (KP_WEB_FETCH_CORE) and the links of
		# its icons (a marker in the built page could not be replaced afterwards: Emscripten's HTML minifier drops comments)
		set(KP_WEB_ICONS "" CACHE STRING "The page's icon links, as HTML (tools/product.sh web: the favicons it puts beside the page)")
		if(KP_WEB_FETCH_CORE)
			set(KP_WEB_FETCH_CORE_JS 1)
			if(NOT KP_WEB_ICONS)
				# the release has no icon of the game's (made from StarCraft.exe): an empty one keeps the browser from asking
				# the server for /favicon.ico on every load
				set(KP_WEB_ICONS "<link rel=\"icon\" href=\"data:,\">")
			endif()
		else()
			set(KP_WEB_FETCH_CORE_JS 0)
		endif()
		configure_file(${KP_APP_DIR}/web/shell.html ${CMAKE_CURRENT_BINARY_DIR}/shell.html @ONLY)
		set_target_properties(koprulu PROPERTIES SUFFIX ".html" LINK_DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/shell.html)
		target_link_options(koprulu PRIVATE -sUSE_WEBGL2=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sFULL_ES3=1
			-sALLOW_MEMORY_GROWTH=1 ${KP_WASM_STACK} -sINITIAL_MEMORY=268435456 -lidbfs.js -sFETCH=1
			"-sEXPORTED_RUNTIME_METHODS=['FS','addRunDependency','removeRunDependency']" --shell-file ${CMAKE_CURRENT_BINARY_DIR}/shell.html ${KP_WEB_LINK})
	elseif(ANDROID)
		target_link_libraries(main PRIVATE GLESv3 log android)
	elseif(IOS)
		target_link_libraries(koprulu PRIVATE "-framework OpenGLES" "-framework UIKit" "-framework UniformTypeIdentifiers")
		if(KP_APP_RESOURCES) # the staged data (tools/product.sh ios) as the bundle's data/
			add_custom_command(TARGET koprulu POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory ${KP_APP_RESOURCES}
				$<TARGET_BUNDLE_CONTENT_DIR:koprulu>/data)
		endif()
		if(KP_APP_ICONS) # the loose icons (converter's generated/icon/ios) which Info.plist's CFBundleIcons names
			add_custom_command(TARGET koprulu POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory ${KP_APP_ICONS}
				$<TARGET_BUNDLE_CONTENT_DIR:koprulu>)
		endif()
		set_target_properties(koprulu PROPERTIES MACOSX_BUNDLE TRUE MACOSX_BUNDLE_GUI_IDENTIFIER ${KP_APP_ID}
			MACOSX_BUNDLE_BUNDLE_NAME "Koprulu Sector" MACOSX_BUNDLE_SHORT_VERSION_STRING ${KP_APP_VERSION} MACOSX_BUNDLE_BUNDLE_VERSION 1
			MACOSX_BUNDLE_INFO_PLIST ${KP_APP_DIR}/ios/Info.plist.in)
	elseif(APPLE)
		target_link_libraries(koprulu PRIVATE "-framework OpenGL" "-framework CoreFoundation")
	elseif(WIN32)
		target_link_libraries(koprulu PRIVATE opengl32)
	elseif(UNIX)
		target_link_libraries(koprulu PRIVATE GL)
	endif()
endif()

# Windows: every executable's manifest sets the UTF-8 code page (src/windows/utf8.manifest; Windows 10 1903 and
# later), so the C library's paths and the A functions take the UTF-8 names the core, SDL and the profile keep: a
# replay, a save or a map named outside ASCII, a profile folder under a user name outside it. MSVC's linker writes a
# manifest of its own, which CMake merges a .manifest source into (mt); mingw links none, so there it is a resource
# (RT_MANIFEST) whose script is written only when its text changes (a configure relinks nothing).
if(WIN32)
	set(KP_WINDOWS_MANIFEST ${CMAKE_CURRENT_SOURCE_DIR}/src/windows/utf8.manifest)
	if(MSVC)
		set(KP_WINDOWS_MANIFEST_SOURCE ${KP_WINDOWS_MANIFEST})
	else()
		enable_language(RC)
		set(KP_WINDOWS_MANIFEST_SOURCE ${CMAKE_CURRENT_BINARY_DIR}/utf8.rc)
		# 1: CREATEPROCESS_MANIFEST_RESOURCE_ID, 24: RT_MANIFEST
		file(CONFIGURE OUTPUT ${KP_WINDOWS_MANIFEST_SOURCE} CONTENT "1 24 \"${KP_WINDOWS_MANIFEST}\"\n" @ONLY)
		set_source_files_properties(${KP_WINDOWS_MANIFEST_SOURCE} PROPERTIES OBJECT_DEPENDS ${KP_WINDOWS_MANIFEST})
	endif()
	get_property(KP_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
	foreach(target ${KP_TARGETS})
		get_target_property(type ${target} TYPE)
		if(type STREQUAL "EXECUTABLE")
			target_sources(${target} PRIVATE ${KP_WINDOWS_MANIFEST_SOURCE})
		endif()
	endforeach()
endif()
