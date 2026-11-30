iwp_add_plugin(iwp_jtag
    SOURCES
        jtagplugin.h
        jtagplugin.cpp
        jtagsession.h
        jtagsession.cpp
        jtagpage.h
        jtagpage.cpp
        jtagpage.ui   # layout drawn in Qt Designer; AUTOUIC makes ui_jtagpage.h
        jtagsettings.h
        jtagsettings.cpp
        pintablemodel.h
        pintablemodel.cpp
        bsdl.h
        jtagchain.h)
