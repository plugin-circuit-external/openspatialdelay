# OpenSpatialDelay as a WCLAP, see circuit-forge/cmake/circuit-forge.cmake for the two configurations. It doesn't need the submodule
# JUCE.
cmake_minimum_required(VERSION 3.25)
project(openspatialdelay-wclap VERSION 1.0.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CIRCUIT_FORGE "${CMAKE_CURRENT_LIST_DIR}/../../circuit-forge" CACHE PATH "circuit-forge checkout")

set(CIRCUIT_FORGE_JUCE_DEFINITIONS
    JucePlugin_Name="OpenSpatialDelay" JucePlugin_Manufacturer="Spatial Media Lab" JucePlugin_VersionString="${PROJECT_VERSION}"
    JucePlugin_IsSynth=0 JucePlugin_WantsMidiInput=0 JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0)
include("${CIRCUIT_FORGE}/cmake/circuit-forge-juce.cmake")

set(ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(SRC "${ROOT}/Source")
set(HERE "${CMAKE_CURRENT_LIST_DIR}")
set(BUNDLE "${CMAKE_BINARY_DIR}/openspatialdelay.wclap")

# Without its HDF5 reader: the sets are packed otherwise, see hrtf/pack.c
file(GLOB MYSOFA_SOURCES CONFIGURE_DEPENDS "${HERE}/libmysofa/src/hrtf/*.c" "${HERE}/libmysofa/src/resampler/*.c")
list(FILTER MYSOFA_SOURCES EXCLUDE REGEX "/reader\\.c$")
add_library(mysofa STATIC ${MYSOFA_SOURCES})
target_include_directories(mysofa PUBLIC "${HERE}/libmysofa/src/hrtf" "${HERE}/libmysofa/config")
target_compile_options(mysofa PRIVATE ${CIRCUIT_FORGE_COMPILE_OPTIONS} -w)

add_library(openspatialdelay_processor OBJECT "${SRC}/PluginProcessor.cpp" "${SRC}/PresetData.cpp" "${SRC}/DopplerVelocity.cpp"
    "${SRC}/TrajectoryEngine.cpp" "${SRC}/FilterBank.cpp" juce/juce_osc_wclap.cpp hrtf/packed_hrtf.cpp hrtf/sets.cpp)
target_include_directories(openspatialdelay_processor PUBLIC "${HERE}" "${HERE}/juce" "${SRC}" "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(openspatialdelay_processor PUBLIC OSD_WCLAP=1)
target_compile_options(openspatialdelay_processor PRIVATE -w)
target_link_libraries(openspatialdelay_processor PUBLIC circuit_forge_juce mysofa)

if(CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    file(GLOB FONTS CONFIGURE_DEPENDS "${ROOT}/fonts/*.ttf")
    # DejaVu Sans has the notes and arrows on the buttons, which the operating system's fonts have natively
    circuit_forge_binary_data(FONT_DATA FontData ${FONTS} "${CIRCUIT_FORGE}/.toolchains/fonts/DejaVuSans.ttf")
    add_executable(openspatialdelay_editor editor.cpp "${SRC}/PluginEditor.cpp" ${FONT_DATA})
    target_compile_options(openspatialdelay_editor PRIVATE -w)
    target_link_libraries(openspatialdelay_editor PRIVATE openspatialdelay_processor)
    circuit_forge_editor(openspatialdelay_editor BUNDLE "${BUNDLE}" PAGE "${HERE}/index.html")
else()
    target_compile_definitions(openspatialdelay_processor PUBLIC OSD_HEADLESS=1)

    set(SETS "")
    foreach(set sadie_d2_ku100 cipic_subject_003 hutubs_pp2 bernschuetz_ku100 mit_kemar_large_pinna)
        set(file "${HERE}/hrtf/${set}.hrtf")
        list(APPEND SET_FILES "${file}")
        foreach(symbol ${set} ${set}_end)
            string(APPEND SETS ".section .rodata.${set},\"\",@\n.globl ${symbol}\n.type ${symbol},@object\n")
            if(symbol MATCHES "_end$")
                string(APPEND SETS "${symbol}:\n.byte 0\n.size ${symbol}, 1\n")
            else()
                string(APPEND SETS ".p2align 4\n${symbol}:\n.incbin \"${file}\"\n.size ${symbol}, .-${symbol}\n")
            endif()
        endforeach()
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/hrtf_sets.S" CONTENT "${SETS}")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/hrtf_sets.S" PROPERTIES OBJECT_DEPENDS "${SET_FILES}")

    add_executable(openspatialdelay_module module.cpp "${CIRCUIT_FORGE}/modules/wclap_juce/plugin.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/hrtf_sets.S")
    target_link_libraries(openspatialdelay_module PRIVATE openspatialdelay_processor)
    circuit_forge_module(openspatialdelay_module BUNDLE "${BUNDLE}")
endif()
