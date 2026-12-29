# include(CheckCompilerFlag)

add_library(kbd_launcher_no_exceptions INTERFACE)

if(MSVC)
    target_compile_options(kbd_launcher_no_exceptions INTERFACE
        $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->
        $<$<COMPILE_LANGUAGE:CXX>:/GR->
    )
    target_compile_definitions(kbd_launcher_no_exceptions INTERFACE
        $<$<COMPILE_LANGUAGE:CXX>:_HAS_EXCEPTIONS=0>
    )
else()
    target_compile_options(kbd_launcher_no_exceptions INTERFACE
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
    )
endif()

add_library(kbd_launcher_first_party INTERFACE)
target_link_libraries(kbd_launcher_first_party INTERFACE kbd_launcher_no_exceptions kbd_launcher_platform)
target_compile_definitions(kbd_launcher_first_party INTERFACE $<$<CONFIG:Debug>:KBD_LAUNCHER_DEBUG>)

if(MSVC)
    target_compile_options(kbd_launcher_first_party INTERFACE
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
        /Zc:preprocessor
        /we4668
        /external:anglebrackets
        /external:W0
    )
else()
    target_compile_options(kbd_launcher_first_party INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Werror=undef
    )
endif()

# EXPERIMENTS
# check_compiler_flag(CXX -nostdlib++ HAVE_CXX_NOSTDLIBXX)
# check_compiler_flag(CXX -nostdinc++ HAVE_CXX_NOSTDLIBXX)
# add_library(kbd_launcher_nostdlibxx INTERFACE)
# if(HAVE_CXX_NOSTDLIBXX)
#     target_compile_options(kbd_launcher_nostdlibxx INTERFACE -nostdlib++)
#     target_link_options(kbd_launcher_nostdlibxx INTERFACE -nostdlib++)
# endif()
