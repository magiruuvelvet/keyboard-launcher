kbd_launcher_feature_pkg(_kbd_launcher_jmdict_expat KBD_LAUNCHER_PLUGIN_JMDICT "jmdict plugin" EXPAT "expat>=2.4")

set(KBD_LAUNCHER_BUILD_PLUGIN_JMDICT FALSE)

if(_kbd_launcher_jmdict_expat)
    kbd_launcher_feature_zlib(KBD_LAUNCHER_BUILD_PLUGIN_JMDICT KBD_LAUNCHER_PLUGIN_JMDICT "jmdict plugin")
endif()

unset(_kbd_launcher_jmdict_expat)
