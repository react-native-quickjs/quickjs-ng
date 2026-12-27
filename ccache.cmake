# Compile through ccache where it is installed: what was compiled before with the same sources and options is taken from its cache.
#
#   -DQJS_CCACHE=OFF, or the environment variable QJS_CCACHE=0     compile without it
#   CMAKE_C_COMPILER_LAUNCHER, CMAKE_CXX_COMPILER_LAUNCHER          a choice of one's own, also an empty one, is kept
#
# Included after project() and before the first target, for the launcher is a property that a target takes when it is made. Projects that compile the
# engine's sources in targets of their own include this file as well. The Visual Studio and Xcode generators know no launcher and are not changed by it.

option(QJS_CCACHE "Compile through ccache where it is installed" ON)
set(_qjs_ccache ${QJS_CCACHE})
if(DEFINED ENV{QJS_CCACHE})
    set(_qjs_ccache $ENV{QJS_CCACHE})
endif()

# cl puts debug information into a file of its own, which ccache cannot keep; emcc has a cache variable of its own (EM_COMPILER_WRAPPER)
if(_qjs_ccache AND NOT MSVC AND NOT EMSCRIPTEN AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    if(QJS_CCACHE_PROGRAM AND NOT EXISTS "${QJS_CCACHE_PROGRAM}")
        unset(QJS_CCACHE_PROGRAM CACHE)         # it was there when this folder was configured, and is not any more
    endif()
    find_program(QJS_CCACHE_PROGRAM ccache NO_CMAKE_FIND_ROOT_PATH)
    mark_as_advanced(QJS_CCACHE_PROGRAM)
    if(QJS_CCACHE_PROGRAM)
        foreach(_qjs_lang C CXX)
            # a compiler that is a link to ccache already needs no second one
            get_filename_component(_qjs_cc "${CMAKE_${_qjs_lang}_COMPILER}" REALPATH)
            if(NOT DEFINED CMAKE_${_qjs_lang}_COMPILER_LAUNCHER AND NOT _qjs_cc MATCHES "ccache(\\.exe)?$")
                set(CMAKE_${_qjs_lang}_COMPILER_LAUNCHER "${QJS_CCACHE_PROGRAM}")
                message(STATUS "Compiling ${_qjs_lang} through ${QJS_CCACHE_PROGRAM} (QJS_CCACHE)")
            endif()
        endforeach()
    endif()
endif()
