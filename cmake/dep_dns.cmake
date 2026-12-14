kbd_launcher_feature_pkg(KBD_LAUNCHER_BUILD_PLUGIN_DNS KBD_LAUNCHER_PLUGIN_DNS "dns plugin" CARES libcares>=1.28)

if(KBD_LAUNCHER_BUILD_PLUGIN_DNS)
    kbd_launcher_feature_pkg(KBD_LAUNCHER_BUILD_DNS_ICU KBD_LAUNCHER_DNS_ICU "dns IDN" DNS_ICU icu-uc)
else()
    set(KBD_LAUNCHER_BUILD_DNS_ICU FALSE)
endif()
