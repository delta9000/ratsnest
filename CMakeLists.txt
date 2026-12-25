cmake_minimum_required(VERSION 3.25)
project(ratsnest CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(RATSNEST_WERROR "Treat warnings as errors" OFF)
option(RATSNEST_SAN "Enable ASan + UBSan for every target" OFF)
# OFF builds a render-only binary (check/render/describe) with no PipeWire
# dependency at all: no headers, no pkg-config, no libpipewire at run time.
option(RATSNEST_PIPEWIRE "Build live play, MIDI input and capture via PipeWire" ON)
option(RATSNEST_CLAP "Build ratsnest.clap, the patch-as-plugin (docs/reference/clap.md)" ON)

add_compile_options(-Wall -Wextra -Wconversion)
# Never fuse a*b+c into an FMA: it rounds differently, so the same patch would
# render different samples depending on the CPU the build targets.
add_compile_options(-ffp-contract=off)
# SSE4.1 (any x86-64 CPU since ~2009) turns floor/round into one instruction
# instead of a branchy sequence; the results are the same bits.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  add_compile_options(-march=x86-64-v2)
endif()
if(RATSNEST_WERROR)
  add_compile_options(-Werror)
endif()
if(RATSNEST_SAN)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer
                      -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

file(GLOB_RECURSE MSCORE_SOURCES CONFIGURE_DEPENDS src/*.cpp)
list(REMOVE_ITEM MSCORE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
if(NOT RATSNEST_PIPEWIRE)
  list(REMOVE_ITEM MSCORE_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/pipewire_out.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/midi_in.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/audio_in.cpp)
endif()
list(FILTER MSCORE_SOURCES EXCLUDE REGEX "/src/plugin/")
if(EMSCRIPTEN)
  list(FILTER MSCORE_SOURCES EXCLUDE REGEX "/(dsp/clap_host|dsp/modules/plugin|engine/(audio_in|controller|midi_in|pipewire_out|rt_runner)|io/watcher)[.]cpp$")
endif()
add_library(mscore STATIC ${MSCORE_SOURCES})
target_include_directories(mscore PUBLIC src)
# The plugin links mscore into a shared object.
set_target_properties(mscore PROPERTIES POSITION_INDEPENDENT_CODE ${RATSNEST_CLAP})

if(EMSCRIPTEN)
  add_executable(compiler web/render.cpp)
  target_link_libraries(compiler PRIVATE mscore)
  set_target_properties(compiler PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/site" SUFFIX ".js")
  target_link_options(compiler PRIVATE --no-entry -sMODULARIZE -sEXPORT_NAME=createCompiler
    -sEXPORTED_FUNCTIONS=_render,_diagnostic -sEXPORTED_RUNTIME_METHODS=ccall,FS
    -sALLOW_MEMORY_GROWTH -sMAXIMUM_MEMORY=536870912 -sSTACK_SIZE=2097152)
  return()
endif()

if(RATSNEST_PIPEWIRE)
  find_package(PkgConfig REQUIRED)
  # 1.6: the MIDI input calls spa_ump_to_midi with conversion state, which
  # older SPA headers do not have (1.4 lacks the state, 1.2 the whole header).
  pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3>=1.6)
  target_link_libraries(mscore PUBLIC PkgConfig::PIPEWIRE)
  target_compile_definitions(mscore PUBLIC RATSNEST_PIPEWIRE=1)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS docs/reference/modules.md)
file(READ docs/reference/modules.md MODULES_DOC)
configure_file(src/modules_doc.cpp.in modules_doc.cpp @ONLY)
add_executable(ratsnest src/main.cpp ${CMAKE_CURRENT_BINARY_DIR}/modules_doc.cpp)
target_link_libraries(ratsnest PRIVATE mscore)

include(FetchContent)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_Declare(doctest
  URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.12.tar.gz)
FetchContent_MakeAvailable(doctest)

# CLAP (docs/reference/clap.md) is header-only (MIT); SOURCE_SUBDIR points at nothing
# so only the headers are fetched, none of CLAP's own targets. The `plugin`
# module loads CLAP plugins (dlopen); ratsnest.clap below is the other way
# round, each .patch in the plugin folder as a CLAP instrument or effect.
FetchContent_Declare(clap
  URL https://github.com/free-audio/clap/archive/refs/tags/1.2.9.tar.gz
  SOURCE_SUBDIR headers-only)
FetchContent_MakeAvailable(clap)
target_include_directories(mscore SYSTEM PUBLIC ${clap_SOURCE_DIR}/include)
target_link_libraries(mscore PUBLIC ${CMAKE_DL_LIBS})

if(RATSNEST_CLAP)
  add_library(ratsnest_clap MODULE src/plugin/clap_plugin.cpp)
  target_link_libraries(ratsnest_clap PRIVATE mscore)
  # Only clap_entry is exported; the engine stays private to the plugin so two
  # builds loaded in one host cannot bind each other's symbols.
  set_target_properties(ratsnest_clap PROPERTIES
    PREFIX "" OUTPUT_NAME ratsnest SUFFIX ".clap" CXX_VISIBILITY_PRESET hidden)
  target_link_options(ratsnest_clap PRIVATE
    -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/clap.map
    -Wl,--as-needed -Wl,--no-undefined)
  set_target_properties(ratsnest_clap PROPERTIES
    LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/clap.map)
endif()

enable_testing()
file(GLOB MSTEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
if(NOT RATSNEST_PIPEWIRE)
  list(FILTER MSTEST_SOURCES EXCLUDE REGEX "/test_pw_buffers[.]cpp$")
endif()
add_executable(mstests ${MSTEST_SOURCES})
target_link_libraries(mstests PRIVATE mscore doctest::doctest)
# One entry per test file, so ctest -j shares them between cores.
foreach(source ${MSTEST_SOURCES})
  get_filename_component(name ${source} NAME_WE)
  string(REGEX REPLACE "^test_" "" name ${name})
  if(RATSNEST_SAN AND name STREQUAL "song_notes")
    continue()  # sanitizers cannot change a note
  endif()
  add_test(NAME unit_${name} COMMAND mstests "-sf=*/tests/test_${name}.cpp" "-tce=render baseline*")
endforeach()
# Every patch rendered and compared to tests/data/render-baseline.txt
# (tests/test_baseline.cpp). Its own entry so ctest -j runs it beside the
# rest. Not under sanitizers: they cannot change a float, and every patch
# already runs sanitized in test_rt_alloc.
if(NOT RATSNEST_SAN)
  add_test(NAME render_baseline COMMAND mstests "-tc=render baseline*")
endif()

# A tiny CLAP plugin for the `plugin` module's tests (tests/test_plugin.cpp).
add_library(rn_test_tone MODULE tests/plugin/test_tone.cpp)
target_include_directories(rn_test_tone SYSTEM PRIVATE ${clap_SOURCE_DIR}/include)
set_target_properties(rn_test_tone PROPERTIES PREFIX "" SUFFIX ".clap")
add_dependencies(mstests rn_test_tone)
target_compile_definitions(mstests PRIVATE
  RATSNEST_TEST_CLAP="$<TARGET_FILE:rn_test_tone>")

# A minimal CLAP host that dlopens the built plugin and drives it the way a
# DAW does: scan, instantiate, play notes, hot-reload, survive a bad save.
if(RATSNEST_CLAP)
  add_executable(clap_host_test tests/plugin/clap_host.cpp)
  target_include_directories(clap_host_test SYSTEM PRIVATE ${clap_SOURCE_DIR}/include)
  target_link_libraries(clap_host_test PRIVATE doctest::doctest ${CMAKE_DL_LIBS})
  add_dependencies(clap_host_test ratsnest_clap)
  add_test(NAME clap_plugin
    COMMAND clap_host_test $<TARGET_FILE:ratsnest_clap>
            ${CMAKE_CURRENT_BINARY_DIR}/clap-test-patches)
endif()

file(GLOB_RECURSE MSPATCHES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/patches/*.patch
  ${CMAKE_CURRENT_SOURCE_DIR}/patches/*.sub)
foreach(patch ${MSPATCHES})
  file(RELATIVE_PATH patch_name ${CMAKE_CURRENT_SOURCE_DIR}/patches ${patch})
  string(REGEX REPLACE "\\.(patch|sub)$" "" patch_name ${patch_name})
  string(REPLACE "/" "_" patch_name ${patch_name})
  add_test(NAME cli_check_${patch_name} COMMAND ratsnest check ${patch})
endforeach()

# `ratsnest play` against a private, headless PipeWire + WirePlumber: output,
# hot reload, a bad save, MIDI in, Ctrl-C. Skipped where PipeWire is absent.
if(RATSNEST_PIPEWIRE)
add_test(NAME live_smoke
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/live_smoke.sh $<TARGET_FILE:ratsnest>)
set_tests_properties(live_smoke PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 120
  ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/lsan-pipewire.supp")
endif()

add_test(NAME cli_render
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 1s -o ${CMAKE_CURRENT_BINARY_DIR}/first.wav)
add_test(NAME cli_check_rejects_bad_patch
  COMMAND ratsnest check ${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt)
set_tests_properties(cli_check_rejects_bad_patch PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_check_song
  COMMAND ratsnest check ${CMAKE_CURRENT_SOURCE_DIR}/patches/tutorial/first-song.trk)
set_tests_properties(cli_check_song PROPERTIES PASS_REGULAR_EXPRESSION "[0-9]+ rows in [0-9]+ steps.*longest")
add_test(NAME cli_check_song_notes
  COMMAND ratsnest check ${CMAKE_CURRENT_SOURCE_DIR}/patches/tutorial/first-song.trk --notes)
set_tests_properties(cli_check_song_notes PROPERTIES PASS_REGULAR_EXPRESSION "harm +A3 +cva C4 +cvb E4 +16 row\\(s\\)  row 0 .*step 1, verse: chords row 0")

add_test(NAME cli_check_patch_notes
  COMMAND ratsnest check ${CMAKE_CURRENT_SOURCE_DIR}/patches/tutorial/first-song.patch --notes)
set_tests_properties(cli_check_patch_notes PROPERTIES PASS_REGULAR_EXPRESSION "\n +0:[0-9.]+ .* row 0 .*\n +0:0[1-9]\\.")

# SysEx voice converter (tools/syx2patch.py): unit tests plus a synthesized
# 32-voice bank converted, checked and rendered by this build's binary.
add_test(NAME syx2patch
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_syx2patch.py
          $<TARGET_FILE:ratsnest>)

add_test(NAME cli_plugins COMMAND ratsnest plugins $<TARGET_FILE:rn_test_tone>)
set_tests_properties(cli_plugins PROPERTIES PASS_REGULAR_EXPRESSION
  "id: \"org.ratsnest.test.tone\".*\n +3 +\"Gain\"  0\\.\\.2  = 1 \\(p base 0\\.500\\)")
add_test(NAME cli_plugins_set COMMAND ratsnest plugins $<TARGET_FILE:rn_test_tone> Gain=0.5)
set_tests_properties(cli_plugins_set PROPERTIES PASS_REGULAR_EXPRESSION
  "\"Gain\"  0\\.\\.2  = 0\\.5 \\(p base 0\\.250\\)")
add_test(NAME cli_plugins_missing COMMAND ratsnest plugins "No Such Plugin")
set_tests_properties(cli_plugins_missing PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_describe COMMAND ratsnest describe additive)
set_tests_properties(cli_describe PROPERTIES PASS_REGULAR_EXPRESSION "number_array")
add_test(NAME cli_describe_doc COMMAND ratsnest describe vca --doc)
set_tests_properties(cli_describe_doc PROPERTIES PASS_REGULAR_EXPRESSION "^## `vca`\n.*clamp\\(gain \\+ cv" FAIL_REGULAR_EXPRESSION "## `out`")
add_test(NAME cli_describe_unknown COMMAND ratsnest describe nonexistent)
set_tests_properties(cli_describe_unknown PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_describe_suggests COMMAND ratsnest describe vcoo)
set_tests_properties(cli_describe_suggests PROPERTIES PASS_REGULAR_EXPRESSION "did you mean 'vco'")

# Durations: 500ms is half a second (not 500 s), 2m is minutes, junk is an error.
add_test(NAME cli_render_ms
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 500ms -o ${CMAKE_CURRENT_BINARY_DIR}/first-ms.wav)
set_tests_properties(cli_render_ms PROPERTIES PASS_REGULAR_EXPRESSION "rendered 0\\.5s")
add_test(NAME cli_render_bad_duration
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 5sec -o ${CMAKE_CURRENT_BINARY_DIR}/first-bad.wav)
set_tests_properties(cli_render_bad_duration PROPERTIES WILL_FAIL TRUE)
# --rate takes a whole rate a device can run at: 0, negatives and junk are errors.
foreach(bad_rate 0 -5 1e9 44100.5 48k)
  add_test(NAME cli_render_bad_rate_${bad_rate}
    COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
            -d 100ms --rate ${bad_rate} -o ${CMAKE_CURRENT_BINARY_DIR}/first-bad.wav)
  set_tests_properties(cli_render_bad_rate_${bad_rate} PROPERTIES
    PASS_REGULAR_EXPRESSION "error: --rate needs a whole sample rate")
endforeach()
add_test(NAME cli_render_unknown_option
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch --duration 5)
set_tests_properties(cli_render_unknown_option PROPERTIES
  PASS_REGULAR_EXPRESSION "unknown option '--duration'")
add_test(NAME cli_check_warns_silent
  COMMAND ratsnest check ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/silent.patch)
set_tests_properties(cli_check_warns_silent PROPERTIES
  PASS_REGULAR_EXPRESSION "warning: nothing is cabled into 'out'")

# --tap: a take per endpoint beside the mix, with its own stats block; a tap
# that does not resolve is an error naming it.
add_test(NAME cli_render_tap
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 1s -o ${CMAKE_CURRENT_BINARY_DIR}/first-tap.wav --tap saw=osc2)
set_tests_properties(cli_render_tap PROPERTIES
  PASS_REGULAR_EXPRESSION "tap saw = osc2 \\(mono\\) -> .*first-tap\\.saw\\.wav\npeak +-?[0-9]")
add_test(NAME cli_render_loudness
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 2s --bits 16 --stats -o ${CMAKE_CURRENT_BINARY_DIR}/first-16.wav)
set_tests_properties(cli_render_loudness PROPERTIES
  PASS_REGULAR_EXPRESSION "true peak +-?[0-9.]+ dBTP.*\nloudness +-?[0-9.]+ LUFS integrated +range +[0-9.]+ LU")
add_test(NAME cli_render_bad_bits
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 100ms --bits 12 -o ${CMAKE_CURRENT_BINARY_DIR}/first-bad.wav)
set_tests_properties(cli_render_bad_bits PROPERTIES PASS_REGULAR_EXPRESSION "error: --bits takes 16, 24 or 32")
# --midi plays a file into a MIDI patch, which otherwise renders silent.
add_test(NAME cli_render_midi
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/keys-poly.patch
          -d 4s --midi ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/scale.mid --stats
          -o ${CMAKE_CURRENT_BINARY_DIR}/keys-midi.wav)
set_tests_properties(cli_render_midi PROPERTIES
  PASS_REGULAR_EXPRESSION "\npeak +-[0-9]?[0-9]\\.[0-9] dBFS")
add_test(NAME cli_render_midi_missing
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/keys-poly.patch
          -d 1s --midi /nonexistent.mid -o ${CMAKE_CURRENT_BINARY_DIR}/keys-missing.wav)
set_tests_properties(cli_render_midi_missing PROPERTIES PASS_REGULAR_EXPRESSION "error: --midi cannot read")
add_test(NAME cli_render_tap_unknown
  COMMAND ratsnest render ${CMAKE_CURRENT_SOURCE_DIR}/patches/first.patch
          -d 1s -o ${CMAKE_CURRENT_BINARY_DIR}/first-tap.wav --tap x=osc3)
set_tests_properties(cli_render_tap_unknown PROPERTIES
  PASS_REGULAR_EXPRESSION "error: --tap x=osc3: .*did you mean")

add_test(NAME cli_render_files
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_render_files.py $<TARGET_FILE:ratsnest>)
add_test(NAME cli_errors
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli_errors.py $<TARGET_FILE:ratsnest>
          $<TARGET_FILE:rn_test_tone>)
add_test(NAME cli_render_song
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_render_song.py $<TARGET_FILE:ratsnest>)
