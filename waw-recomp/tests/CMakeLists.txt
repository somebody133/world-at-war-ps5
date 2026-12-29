# The checks `ctest` runs, on a PC: the runtime's own sources against a made-up
# guest and made-up data. No disc, no game file and no console is involved.
#
#   cmake -S . -B build-tests -G Ninja && ninja -C build-tests
#   ctest --test-dir build-tests --output-on-failure
#
# Where Vulkan's headers and loader are missing, the few that need them are left out.
find_package(Threads REQUIRED)
find_package(Vulkan QUIET)
include(${CMAKE_SOURCE_DIR}/cmake/opus.cmake)
set(ROOT "${CMAKE_SOURCE_DIR}")

# waw_test(<name> [FROM <tests/file, without .cpp>] [SOURCES ...] [DEFINES ...] [DIRS ...] [LIBS ...])
# Compiled as the campaign is; WAW_TITLE_MP=1 among DEFINES makes it the multiplayer.
function(waw_test name)
    cmake_parse_arguments(T "" "FROM" "SOURCES;DEFINES;DIRS;LIBS" ${ARGN})
    if(NOT T_FROM)
        set(T_FROM ${name})
    endif()
    list(TRANSFORM T_SOURCES PREPEND "${ROOT}/")
    list(TRANSFORM T_DIRS PREPEND "${ROOT}/")
    add_executable(${name} "${ROOT}/tests/${T_FROM}.cpp" ${T_SOURCES})
    target_include_directories(${name} PRIVATE ${T_DIRS} "${ROOT}" "${ROOT}/runtime" "${ROOT}/runtime/gpu"
        "${ROOT}/runtime/gpu/vulkan" "${ROOT}/tests/stubs")
    target_compile_definitions(${name} PRIVATE MW3_TITLE=1 WAW_TITLE=1 ${T_DEFINES})
    target_link_libraries(${name} PRIVATE Threads::Threads ${T_LIBS})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
endfunction()

# ---- this release: the bots' line, what the log never says ------------------
waw_test(bot_connect_test SOURCES runtime/install/crypto.cpp)
waw_test(log_private_test)

# ---- files, saves and the disc ----------------------------------------------
set(OBJECTS runtime/kernel/objects.cpp runtime/busy_waits.cpp)
set(DISC runtime/kernel/volume.cpp runtime/install/crypto.cpp launcher/disc.cpp)
waw_test(durable_test SOURCES runtime/kernel/durable.cpp)
waw_test(checkpoint_gate_test)
waw_test(save_mend_test SOURCES runtime/kernel/save_mend.cpp)
waw_test(file_commit_test)
waw_test(content_names_test)
waw_test(copy_lock_test)
waw_test(disc_folder_test SOURCES ${DISC})
waw_test(xex_header_test SOURCES runtime/install/xex.cpp third_party/libmspack/lzxd.c
    DEFINES MW2_HAVE_LZX=1 DIRS third_party/libmspack)
waw_test(achievements_test SOURCES runtime/xdbf.cpp runtime/achievement_store.cpp runtime/toast.cpp runtime/kernel/durable.cpp)

# ---- the console's kernel ---------------------------------------------------
waw_test(guest_format_test)
waw_test(guest_layout_test)
waw_test(dpc_queue_test)
waw_test(sha_test SOURCES runtime/kernel/sha.cpp)
waw_test(kernel_heap_test)
waw_test(kernel_memory_test SOURCES runtime/kernel/memory.cpp)
waw_test(kernel_threads_test SOURCES runtime/kernel/threads.cpp ${OBJECTS})
waw_test(kernel_objects_test SOURCES ${OBJECTS})
waw_test(kernel_sync_test SOURCES runtime/kernel/sync.cpp ${OBJECTS})
waw_test(kernel_dpc_test SOURCES runtime/kernel/dpc.cpp ${OBJECTS})
waw_test(kernel_wait_hold_test SOURCES runtime/kernel/sync_objects.cpp ${OBJECTS})
waw_test(kernel_files_test SOURCES runtime/kernel/files.cpp ${DISC} ${OBJECTS} runtime/kernel/durable.cpp runtime/kernel/dirty_disc.cpp)
waw_test(kernel_input_test SOURCES runtime/kernel/input.cpp runtime/console_queue.cpp)
waw_test(kernel_profile_test SOURCES runtime/kernel/profile.cpp runtime/kernel/durable.cpp)
waw_test(console_cancel_test SOURCES runtime/console_queue.cpp)
set(XAM runtime/kernel/xam.cpp ${OBJECTS} runtime/kernel/dirty_disc.cpp runtime/waw_lobby.cpp runtime/waw_motd.cpp runtime/waw_texts.cpp)
waw_test(kernel_xam_test SOURCES ${XAM})
waw_test(kernel_xam_mp_test FROM kernel_xam_test SOURCES ${XAM} runtime/online/boards.cpp runtime/waw_boards.cpp DEFINES WAW_TITLE_MP=1)
# Again with an event's set letting the waiting threads go itself.
foreach(what objects threads sync dpc)
    add_test(NAME kernel_${what}_set_lets_go_test COMMAND kernel_${what}_test)
    set_tests_properties(kernel_${what}_set_lets_go_test PROPERTIES TIMEOUT 120 ENVIRONMENT "MW2_SET_LETS_GO=1")
endforeach()
add_test(NAME kernel_input_scripted COMMAND kernel_input_test scripted)

# ---- the run: threads, crashes, the log, being held ---------------------------
foreach(plain log_repeat_test said_once_test unwind_guard_test title_pulse_test stack_dump_level_test
              frame_rate_test pause_gate_test away_policy_test blank_hold_test blank_locked_rate_test
              bot_slot_test bot_weapon_test audio_cushion_test)
    waw_test(${plain})
endforeach()
waw_test(exit_guard_test SOURCES runtime/exit_guard.cpp)
waw_test(driver_variables_test SOURCES runtime/settings.cpp)

# ---- the graphics chip --------------------------------------------------------
foreach(plain picture_probe_test surface_transform_test present_clock_test bind_state_test miss_budget_test vertex_window_test
              parallel_pipelines_test batch_watch_test warmup_progress_test textures_ahead_test pwl_gamma_test
              superseded_records_test stream_format_test pipeline_cache_test lose_device_test scene_share_test)
    waw_test(${plain})
endforeach()
waw_test(adaptive_test SOURCES runtime/adaptive_governor.cpp)
waw_test(device_commands_test DEFINES MW2_VULKAN_SOURCES="${ROOT}/runtime/gpu/vulkan")
waw_test(texture_volume_test SOURCES runtime/gpu/texture.cpp)
waw_test(gpu_command_processor_test SOURCES runtime/gpu/command_processor.cpp)
set(TRANSLATOR runtime/gpu/vulkan/shader_translator.cpp runtime/gpu/vulkan/spirv.cpp)
foreach(shader pwl_readback_shader_test untested_program_test param_gen_test relaxed_pixels_test gradients_test
               sequencer_loops_test vertex_position_test predicated_setp_test depth_export_test
               unwritten_acts_test)
    waw_test(${shader} SOURCES ${TRANSLATOR})
endforeach()

# ---- sound --------------------------------------------------------------------
waw_test(xma_ring_test SOURCES runtime/apu/xma.cpp DIRS tests/avstub)
waw_test(xma_pad_test FROM xma_ring_test SOURCES runtime/apu/xma.cpp DIRS tests/avstub DEFINES MW2_PS5=1)
waw_test(waw_sound_alias_test SOURCES runtime/waw_sound_alias.cpp DEFINES WAW_TITLE_MP=1)
waw_test(waw_pad_sounds_test SOURCES runtime/waw_pad_sounds.cpp DEFINES WAW_TITLE_MP=1 MW2_PS5=1)
waw_test(voice_engine_test SOURCES runtime/voice/engine.cpp LIBS opus)
waw_test(voice_link_test SOURCES runtime/voice/engine.cpp runtime/voice/link.cpp LIBS opus)

# ---- the game's menus and playing together ------------------------------------
waw_test(waw_playlists_test DEFINES MW2_PLAYLISTS="${ROOT}/relay/playlists_waw.info")
waw_test(waw_texts_test SOURCES runtime/waw_texts.cpp runtime/waw_menu_text.cpp)
waw_test(waw_lobby_test SOURCES runtime/waw_lobby.cpp DEFINES WAW_TITLE_MP=1)
# The job workers while the game is held, in each program, with the idle wait off and on.
waw_test(waw_job_wait_test SOURCES runtime/waw_job_wait.cpp ${OBJECTS})
waw_test(waw_job_wait_mp_test FROM waw_job_wait_test SOURCES runtime/waw_job_wait.cpp ${OBJECTS} DEFINES WAW_TITLE_MP=1)
foreach(program waw_job_wait_test waw_job_wait_mp_test)
    foreach(idle off idle)
        add_test(NAME ${program}_${idle} COMMAND ${program} ${idle})
    endforeach()
endforeach()
waw_test(demonware_test SOURCES runtime/online/demonware.cpp runtime/kernel/durable.cpp)
waw_test(online_lookup_test)
waw_test(online_start_test)
waw_test(online_server_test SOURCES runtime/online/server.cpp runtime/online/host_relay.cpp)
add_test(NAME online_server_exit_test COMMAND online_server_test exit)
waw_test(online_host_test SOURCES runtime/online/host_relay.cpp)
waw_test(online_invite_test SOURCES runtime/online/players.cpp)
waw_test(online_boards_test SOURCES runtime/online/boards.cpp runtime/online/players.cpp runtime/waw_boards.cpp DEFINES WAW_TITLE_MP=1)

# ---- what the console needs, against stand-ins for its system calls -------------
waw_test(ps5_buttons_test SOURCES runtime/ps5/buttons.cpp DEFINES MW2_PS5=1)
waw_test(ps5_frame_log_test SOURCES runtime/ps5/frame_log.cpp DEFINES MW2_PS5=1)
waw_test(ps5_invite_test SOURCES runtime/ps5/invite.cpp runtime/screen.cpp DEFINES MW2_PS5=1)
waw_test(ps5_router_test SOURCES runtime/ps5/router.cpp DEFINES MW2_PS5=1)
waw_test(ps5_old_logs_test)
waw_test(ps5_signin_test SOURCES runtime/signin.cpp runtime/screen.cpp DEFINES MW2_PS5=1)
set(MENU runtime/ps5/debug_menu.cpp runtime/ps5/frame_gen.cpp runtime/ps5/address.cpp runtime/ps5/password.cpp
    runtime/ps5/router.cpp runtime/ps5/keyboard.cpp runtime/screen.cpp)
waw_test(ps5_debug_menu_test SOURCES ${MENU} DEFINES MW2_PS5=1)
if(UNIX AND NOT APPLE)
    waw_test(ps5_memory_test SOURCES runtime/ps5/memory.cpp runtime/guest_memory.cpp runtime/gpu/memory_watch.cpp
        DIRS tests/ps5 config/abi/waw DEFINES MW2_PS5=1)
endif()

if(Vulkan_FOUND)
    set(VK DEFINES MW2_HAVE_VULKAN=1 LIBS Vulkan::Vulkan)
    waw_test(bc_decoder_test SOURCES runtime/gpu/vulkan/bc_decoder.cpp ${VK})
    waw_test(host_read_test ${VK})
    waw_test(shrink_test SOURCES runtime/gpu/vulkan/shrink.cpp ${VK})
    waw_test(param_gen_draw_test SOURCES ${TRANSLATOR} runtime/gpu/vulkan/pipeline.cpp runtime/gpu/vulkan/bc_decoder.cpp ${VK})
    waw_test(ps5_io_test SOURCES runtime/ps5/input.cpp runtime/ps5/audio.cpp runtime/ps5/display.cpp runtime/ps5/process.cpp
        ${MENU} runtime/ps5/lookup.cpp runtime/online/host_relay.cpp DIRS tests/ps5
        DEFINES MW2_PS5=1 MW2_HAVE_VULKAN=1 LIBS Vulkan::Vulkan)
    file(GLOB FRAMEGEN RELATIVE "${ROOT}" CONFIGURE_DEPENDS "${ROOT}/third_party/framegen/*/*.cpp")
    waw_test(frame_maker_test SOURCES runtime/gpu/vulkan/frame_maker.cpp runtime/ps5/frame_gen.cpp ${FRAMEGEN}
        DEFINES MW2_PS5=1 MW2_HAVE_VULKAN=1 LIBS Vulkan::Vulkan)
    waw_test(ps5_voice_test SOURCES runtime/ps5/voice.cpp runtime/ps5/pad_sounds.cpp runtime/voice/engine.cpp runtime/voice/link.cpp
        DEFINES MW2_PS5=1 WAW_TITLE_MP=1 LIBS opus)
endif()

# These measure time, so nothing else runs beside them.
foreach(timed ps5_voice_test ps5_io_test online_host_test)
    if(TEST ${timed})
        set_tests_properties(${timed} PROPERTIES RUN_SERIAL TRUE)
    endif()
endforeach()
