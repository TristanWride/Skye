skye_add_test (entity_registry_test entity_registry_test.cpp)
skye_add_test (id_allocator_test id_allocator_test.cpp)
skye_add_test (event_system_test event_system_test.cpp)
skye_add_test (component_type_test component_type_test.cpp)
skye_add_test (sparse_set_test sparse_set_test.cpp)
skye_add_test (control_names_test control_names_test.cpp)
skye_add_test (config_test config_test.cpp)
skye_add_test (ini_test ini_test.cpp)
skye_add_test (saved_bindings_test saved_bindings_test.cpp)
skye_add_test (saved_controls_test saved_controls_test.cpp)
skye_add_test (mock_storage_test mock_storage_test.cpp)
skye_add_test (options_test options_test.cpp)
skye_add_test (options_config_test options_config_test.cpp)
skye_add_test (sdl_storage_test sdl_storage_test.cpp)
target_link_libraries (skye_sdl_storage_test skye::sdl SDL3::SDL3)
skye_add_test (entity_component_test entity_component_test.cpp)
skye_add_test (component_storage_test component_storage_test.cpp)
skye_add_test (mock_input_service_test mock_input_service_test.cpp)
skye_add_test (input_system_test input_system_test.cpp)
skye_add_test (sdl_input_service_test sdl_input_service_test.cpp)
target_link_libraries (skye_sdl_input_service_test skye::sdl SDL3::SDL3)
skye_add_test (sdl_input_codes_test sdl_input_codes_test.cpp)
target_link_libraries (skye_sdl_input_codes_test skye::sdl SDL3::SDL3)
skye_add_test (mock_window_manager_test mock_window_manager_test.cpp)
skye_add_test (sdl_window_manager_test sdl_window_manager_test.cpp)
target_link_libraries (skye_sdl_window_manager_test skye::sdl SDL3::SDL3)

# Programs built on skye::sdl_main, Skye's SDL entry point, so SDL's main callbacks run them as they would a game. Each
# one (in app/) defines skye::CreateApp() for one scenario; its test runs it under SDL's offscreen video driver and
# checks the exit code. Helpers shared by the programs live in skye_sdl_app_test_support.
add_library (skye_sdl_app_test_support STATIC app/app_test.cpp)
target_link_libraries (skye_sdl_app_test_support PUBLIC skye::skye PRIVATE SDL3::SDL3)
target_compile_features (skye_sdl_app_test_support PRIVATE cxx_std_23)
set_target_properties (skye_sdl_app_test_support PROPERTIES FOLDER skye/tests)

# Builds the program skye_sdl_app_<name of SOURCE> from SOURCE, linking any further libraries given after
# EXPECTED_EXIT_CODE, and adds the test skye.SDLApp.NAME, which passes only if the program exits with EXPECTED_EXIT_CODE.
function (skye_add_app_test NAME SOURCE EXPECTED_EXIT_CODE)
  get_filename_component (program ${SOURCE} NAME_WE)
  set (target skye_sdl_app_${program})
  add_executable (${target} ${SOURCE})
  target_link_libraries (${target} skye::sdl_main skye_sdl_app_test_support ${ARGN})
  target_compile_features (${target} PRIVATE cxx_std_23)
  skye_copy_asan_runtime (${target})
  set_target_properties (${target} PROPERTIES FOLDER skye/tests)

  add_test (NAME skye.SDLApp.${NAME}
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:${target}> -DEXPECTED_EXIT_CODE=${EXPECTED_EXIT_CODE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit_code.cmake
  )
  set_tests_properties (skye.SDLApp.${NAME} PROPERTIES ENVIRONMENT SDL_VIDEO_DRIVER=offscreen LABELS skye)
endfunction ()

skye_add_app_test (QuitArrivesThroughTheInputSystem app/quit_arrives_through_the_input_system.cpp 0 SDL3::SDL3)
skye_add_app_test (NullAppFailsInitialisation app/null_app_fails_initialisation.cpp 1)
skye_add_app_test (ThrowingCreateAppFailsInitialisation app/throwing_create_app_fails_initialisation.cpp 1)
skye_add_app_test (FailureFromIterateFails app/failure_from_iterate_fails.cpp 1)
skye_add_app_test (ThrowingIterateFails app/throwing_iterate_fails.cpp 1)
skye_add_app_test (GraphicsConfigLoadsBeforeTheApp app/graphics_config_loads_before_the_app.cpp 0)
skye_add_app_test (SavedControlsApplyBeforeTheFirstFrame app/saved_controls_apply_before_the_first_frame.cpp 0)
skye_add_test (render_system_test render_system_test.cpp)
skye_add_test (mock_graphics_device_2d_test mock_graphics_device_2d_test.cpp)
skye_add_test (sdl_gpu_device_2d_test sdl_gpu_device_2d_test.cpp)
target_link_libraries (skye_sdl_gpu_device_2d_test skye::sdl SDL3::SDL3)
