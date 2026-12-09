# dependency build types
#   project Debug, RelWithDebInfo -> dependencies RelWithDebInfo
#   project Release, MinSizeRel   -> dependencies Release
#   KBD_LAUNCHER_DEPS_DEBUG=ON    -> dependencies Debug

function(kbd_launcher_dependency_config out_var config)
    string(TOUPPER "${config}" config_upper)
    if(KBD_LAUNCHER_DEPS_DEBUG)
        set(mapped Debug)
    elseif(config_upper MATCHES "^(DEBUG|RELWITHDEBINFO)$")
        set(mapped RelWithDebInfo)
    elseif(config_upper MATCHES "^(RELEASE|MINSIZEREL)$")
        set(mapped Release)
    else()
        message(FATAL_ERROR
            "kbd-launcher: build type '${config}' has no dependency mapping; "
            "known are Debug, RelWithDebInfo, Release and MinSizeRel"
        )
    endif()
    set(${out_var} ${mapped} PARENT_SCOPE)
endfunction()

function(kbd_launcher_setup_dependency_build_type)
    get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(multi_config)
        set(configs ${CMAKE_CONFIGURATION_TYPES})
    else()
        set(configs ${CMAKE_BUILD_TYPE})
    endif()

    set(languages C CXX)
    # snapshot before any write, a mapped configuration may be another one's source
    foreach(lang IN LISTS languages)
        foreach(source IN ITEMS DEBUG RELWITHDEBINFO RELEASE)
            set(original_${lang}_${source} "${CMAKE_${lang}_FLAGS_${source}}")
        endforeach()
    endforeach()

    set(summary "")
    if(configs)
        foreach(config IN LISTS configs)
            kbd_launcher_dependency_config(mapped "${config}")
            string(TOUPPER "${config}" config_upper)
            string(TOUPPER "${mapped}" mapped_upper)
            foreach(lang IN LISTS languages)
                set(CMAKE_${lang}_FLAGS_${config_upper} "${original_${lang}_${mapped_upper}}" PARENT_SCOPE)
            endforeach()
            list(APPEND summary "${config} -> ${mapped}")
        endforeach()
    else()
        kbd_launcher_dependency_config(mapped Debug)
        string(TOUPPER "${mapped}" mapped_upper)
        foreach(lang IN LISTS languages)
            set(CMAKE_${lang}_FLAGS "${CMAKE_${lang}_FLAGS} ${original_${lang}_${mapped_upper}}" PARENT_SCOPE)
        endforeach()
        list(APPEND summary "none -> ${mapped}")
    endif()

    list(JOIN summary ", " summary_text)
    message(STATUS "kbd-launcher: dependency build type ${summary_text}")
endfunction()

kbd_launcher_setup_dependency_build_type()
