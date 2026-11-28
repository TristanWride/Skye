skye_add_test (entity_registry_test entity_registry_test.cpp)
skye_add_test (id_allocator_test id_allocator_test.cpp)
skye_add_test (event_system_test event_system_test.cpp)
skye_add_test (component_type_test component_type_test.cpp)
skye_add_test (sparse_set_test sparse_set_test.cpp)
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

# A program built on skye::sdl_main, Skye's SDL entry point, so SDL's main callbacks run it as they would a game. Each
# test runs one scenario (see sdl_app_test.cpp) under SDL's offscreen video driver and checks the exit code.
add_executable (skye_sdl_app_test sdl_app_test.cpp)
target_link_libraries (skye_sdl_app_test skye::sdl_main SDL3::SDL3)
target_compile_features (skye_sdl_app_test PRIVATE cxx_std_23)
skye_copy_asan_runtime (skye_sdl_app_test)
set_target_properties (skye_sdl_app_test PROPERTIES FOLDER skye/tests)

function (skye_add_app_test NAME SCENARIO EXPECTED_EXIT_CODE)
  add_test (NAME skye.SDLApp.${NAME}
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:skye_sdl_app_test> -DARG=${SCENARIO} -DEXPECTED_EXIT_CODE=${EXPECTED_EXIT_CODE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit_code.cmake
  )
  set_tests_properties (skye.SDLApp.${NAME} PROPERTIES ENVIRONMENT SDL_VIDEO_DRIVER=offscreen LABELS skye)
endfunction ()

skye_add_app_test (QuitArrivesThroughTheInputSystem quit 0)
skye_add_app_test (NullAppFailsInitialisation null 1)
skye_add_app_test (ThrowingCreateAppFailsInitialisation throw 1)
skye_add_app_test (FailureFromIterateFails iterate-failure 1)
skye_add_app_test (ThrowingIterateFails iterate-throw 1)
