# DCMTK 3.7.0 supports compile-only checks through DCMTK_NO_TRY_RUN. Its
# Android configuration still starts the emulator even when execution is off.
# Carry this guard until the release build works without it.
function(guard_android_block file original replacement)
    file(READ "${file}" contents)
    string(FIND "${contents}" "${replacement}" already_patched)
    if(NOT already_patched EQUAL -1)
        return()
    endif()
    string(FIND "${contents}" "${original}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "DCMTK 3.7.0 Android configuration differs from the pinned source")
    endif()
    string(REPLACE "${original}" "${replacement}" contents "${contents}")
    file(WRITE "${file}" "${contents}")
endfunction()

guard_android_block(CMakeLists.txt "elseif(ANDROID)" "elseif(ANDROID AND NOT DCMTK_NO_TRY_RUN)")
guard_android_block(CMake/dcmtkPrepare.cmake
    "elseif(ANDROID)\n    include(\"\${DCMTK_CMAKE_INCLUDE}CMake/dcmtkUseAndroidSDK.cmake\")"
    "elseif(ANDROID AND NOT DCMTK_NO_TRY_RUN)\n    include(\"\${DCMTK_CMAKE_INCLUDE}CMake/dcmtkUseAndroidSDK.cmake\")")
guard_android_block(CMake/dcmtkPrepare.cmake
    "if(ANDROID)\n    unset(DCMTK_TRY_RUN_ANDROID_RUNTIME_INSTALLED CACHE)"
    "if(ANDROID AND NOT DCMTK_NO_TRY_RUN)\n    unset(DCMTK_TRY_RUN_ANDROID_RUNTIME_INSTALLED CACHE)")
