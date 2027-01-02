DESTDIR = $$PWD/../_out/bin

TARGET = thee
TEMPLATE = app
CONFIG += console c++17
CONFIG -= app_bundle
CONFIG -= qt

win32:INCLUDEPATH += C:/googletest-1.17.0/googletest/include

LIBS += -lgtest
win32:CONFIG(debug,debug|release):LIBS += -LC:/googletest-1.17.0/build/lib/Debug
win32:CONFIG(release,debug|release):LIBS += -LC:/googletest-1.17.0/build/lib/Release

INCLUDEPATH += $$PWD/../src

SOURCES += \
        ../src/Global.cpp \
        ../src/checked_operator.cpp \
        ../src/main.cpp \
        ../src/tests.cpp \
        ../src/theecalc.cpp \
        ../src/theefunc.cpp \
        ../src/theelang.cpp

HEADERS += \
    ../src/Global.h \
    ../src/checked_operator.h \
    ../src/fmt.h \
    ../src/joinpath.h \
    ../src/strformat.h \
    ../src/tests.h \
    ../src/theecalc.h \
    ../src/theefunc.h \
    ../src/theelang.h \
    ../src/toi.h

DISTFILES += \
	../Makefile \
	../theesamples/sum100.thee
