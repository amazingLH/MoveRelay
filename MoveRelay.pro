# Qt Creator: select the MSVC 2017 x64 kit and Release.
TEMPLATE = app
TARGET = MoveRelay
QT += core network widgets websockets
CONFIG += c++17
CONFIG -= debug_and_release
msvc:QMAKE_CXXFLAGS += /utf-8
DESTDIR = $$OUT_PWD/bin
OBJECTS_DIR = $$OUT_PWD/obj_MoveRelay
DEFINES += MR_IDE
INCLUDEPATH += $$PWD/include

# Desktop client
SOURCES += src/desktop/main.cpp \
           src/domain/dispatch.cpp
HEADERS += $$files(include/*.h, true)

# CMake builds the online server separately. Keep it visible in Creator.
OTHER_FILES += $$files(src/transport/*.cpp) \
               $$files(src/application/*.cpp) \
               $$files(src/repository/*.cpp) \
               $$files(src/infrastructure/*.cpp)
OTHER_FILES += $$files(tests/*.cpp, true) $$files(tests/*.py, true) \
               $$files(scripts/verification/*.py) $$files(db/postgres/*.sql)
OTHER_FILES += local_service.py openapi.json README.md DEPLOY.md CMakeLists.txt
OTHER_FILES += TRAE_Agent_BG/compose.yaml TRAE_Agent_BG/search.py \
               TRAE_Agent_BG/semantic.py TRAE_Agent_BG/guide.md \
               TRAE_Agent_BG/pgclient.py TRAE_Agent_BG/business.py TRAE_Agent_BG/setup.py TRAE_Agent_BG/start.cmd TRAE_Agent_BG/Dockerfile
