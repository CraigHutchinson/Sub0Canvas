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
endfunction()
