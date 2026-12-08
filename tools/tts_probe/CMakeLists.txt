add_executable(tts_probe main.cpp)

target_compile_definitions(tts_probe PRIVATE UNICODE _UNICODE NOMINMAX)

set_target_properties(tts_probe PROPERTIES OUTPUT_NAME "tts_probe" WIN32_EXECUTABLE OFF)
