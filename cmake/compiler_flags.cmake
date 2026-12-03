add_library(kbd_launcher_no_exceptions INTERFACE)

if(MSVC)
    # overrides CMake's default /EHsc, which MSVC reports as warning D9025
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
    # C4668 is MSVC's -Wundef; system headers trip it, hence angle-bracket includes count as
    # external and stay silent. unverified until the Windows port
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
