# Sub0Platform v0.2.0 supplies GCC-only private flags. Remove just those flags
# when building its source with MSVC; retire this adapter when the pin supports MSVC.
function(sub0canvas_fix_platform_msvc)
  if(MSVC AND TARGET sub0platform)
    get_target_property(options sub0platform COMPILE_OPTIONS)
    if(options)
      list(REMOVE_ITEM options -Wall -Wextra -Werror)
      set_property(TARGET sub0platform PROPERTY COMPILE_OPTIONS "${options}")
    endif()
  endif()
  # The pinned release uses strerror; Windows Clang diagnoses the UCRT's
  # deprecation of that function as an error under its own -Werror policy.
  if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND TARGET sub0platform)
    target_compile_definitions(sub0platform PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
endfunction()
