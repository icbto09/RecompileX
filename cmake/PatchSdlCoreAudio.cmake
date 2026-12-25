set(sdlCoreAudioPatch "${CMAKE_CURRENT_BINARY_DIR}/sdl-coreaudio.patch")
set(sdlCoreAudioSource src/audio/coreaudio/SDL_coreaudio.m)
set(sdlCoreAudioOriginal "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/SDL2/${sdlCoreAudioSource}")
set(sdlCoreAudioPatchDir "${CMAKE_CURRENT_BINARY_DIR}/sdl-coreaudio-patch")
set(sdlCoreAudioPatched "${CMAKE_CURRENT_BINARY_DIR}/sdl-coreaudio/${sdlCoreAudioSource}")
file(CONFIGURE OUTPUT "${sdlCoreAudioPatch}" CONTENT [=[
--- a/src/audio/coreaudio/SDL_coreaudio.m
+++ b/src/audio/coreaudio/SDL_coreaudio.m
@@ -1318,6 +1318,14 @@
 #endif
 }

+#ifndef MACOSX_COREAUDIO
+static void COREAUDIO_DetectDevices(void)
+{
+    SDL_AddAudioDevice(SDL_FALSE, DEFAULT_OUTPUT_DEVNAME, NULL, (void *)((size_t)0x1));
+    SDL_AddAudioDevice(SDL_TRUE, DEFAULT_INPUT_DEVNAME, NULL, (void *)((size_t)0x2));
+}
+#endif
+
 static SDL_bool COREAUDIO_Init(SDL_AudioDriverImpl *impl)
 {
     /* Set the function pointers */
@@ -1330,7 +1338,7 @@
     impl->DetectDevices = COREAUDIO_DetectDevices;
     AudioObjectAddPropertyListener(kAudioObjectSystemObject, &devlist_address, device_list_changed, NULL);
 #else
-    impl->OnlyHasDefaultOutputDevice = SDL_TRUE;
+    impl->DetectDevices = COREAUDIO_DetectDevices;
     impl->OnlyHasDefaultCaptureDevice = SDL_TRUE;
 #endif

]=] @ONLY)

configure_file("${sdlCoreAudioOriginal}" "${sdlCoreAudioPatchDir}/${sdlCoreAudioSource}" COPYONLY)
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
        git apply --no-index --whitespace=nowarn "${sdlCoreAudioPatch}"
    WORKING_DIRECTORY "${sdlCoreAudioPatchDir}"
    COMMAND_ERROR_IS_FATAL ANY
)
get_target_property(sdlCoreAudioSources SDL2-static SOURCES)
if(NOT sdlCoreAudioOriginal IN_LIST sdlCoreAudioSources)
    message(FATAL_ERROR "SDL2-static no longer builds ${sdlCoreAudioSource}; review the CoreAudio patch")
endif()
configure_file("${sdlCoreAudioPatchDir}/${sdlCoreAudioSource}" "${sdlCoreAudioPatched}" COPYONLY)
get_filename_component(sdlCoreAudioSourceDir "${sdlCoreAudioOriginal}" DIRECTORY)
set_property(SOURCE "${sdlCoreAudioPatched}" TARGET_DIRECTORY SDL2-static APPEND PROPERTY INCLUDE_DIRECTORIES "${sdlCoreAudioSourceDir}")
list(REMOVE_ITEM sdlCoreAudioSources "${sdlCoreAudioOriginal}")
list(APPEND sdlCoreAudioSources "${sdlCoreAudioPatched}")
set_property(TARGET SDL2-static PROPERTY SOURCES "${sdlCoreAudioSources}")
