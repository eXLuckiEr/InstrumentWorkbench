# UNI-T UT61E+ multimeter: reading and graph. The message format is in ut61core.h (no Qt, tested by tools/ut61core_test.cpp).
iwp_add_plugin(iwp_ut61eplus
    SOURCES
        ut61core.h
        ut61eplusframer.h
        ut61eplusplugin.h
        ut61eplusplugin.cpp
        ut61eplussession.h
        ut61eplussession.cpp
        ut61epluspage.h
        ut61epluspage.cpp)
