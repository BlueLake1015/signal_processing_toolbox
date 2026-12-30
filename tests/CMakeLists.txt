# Each program tests one area, in groups that ctest -j runs at the same time
function(xvsig_test name groups)
  add_executable(test_${name} test_${name}.cpp)
  target_link_libraries(test_${name} PRIVATE XvSignal)
  foreach(group RANGE 1 ${groups})
    add_test(NAME ${name}_${group} COMMAND test_${name} ${group}/${groups})
  endforeach()
endfunction()
xvsig_test(formats 5)
xvsig_test(video 9)
xvsig_test(hdr 7)
xvsig_test(filters 8)
xvsig_test(image 3)
xvsig_test(audio 10)
target_link_libraries(test_video PRIVATE xvsig_zimg)

# The colour formulas are not part of the interface
foreach(name hdr image)
  target_sources(test_${name} PRIVATE "${PROJECT_SOURCE_DIR}/src/video/Color.cpp")
  target_include_directories(test_${name} PRIVATE "${PROJECT_SOURCE_DIR}/src")
endforeach()

add_executable(test_api test_api.c)
target_link_libraries(test_api PRIVATE XvSignal)
add_test(NAME api COMMAND test_api)
if(MSVC)
  target_compile_options(test_api PRIVATE /W4)
else()
  target_compile_options(test_api PRIVATE -std=c99 -pedantic -Wall -Wextra -Werror)
endif()

# Every library in every operation; one test for each operation
add_executable(test_libraries test_libraries.cpp)
target_link_libraries(test_libraries PRIVATE XvSignal)
foreach(test video_convert video_resize video_tonemap video_sharpen video_blur video_denoise video_deband video_deinterlace video_stabilize
        video_upscale video_interpolate video_lut video_color video_compare video_effect video_graph image_decode image_encode
        audio_resample audio_stretch audio_denoise audio_voice audio_effect audio_graph audio_analyze audio_fft)
  string(REPLACE "_" ";" parts ${test})
  add_test(NAME library_${test} COMMAND test_libraries ${parts})
  set_tests_properties(library_${test} PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
endforeach()

find_package(Threads REQUIRED)
add_executable(test_threads test_threads.cpp)
target_link_libraries(test_threads PRIVATE XvSignal Threads::Threads)
add_test(NAME threads COMMAND test_threads)
set_tests_properties(threads PROPERTIES TIMEOUT 300)

# Has scripts/make_vs_projects.py been run after adding or removing a source file?
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_FOUND AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME vs_projects COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/scripts/make_vs_projects.py" --check)
endif()
