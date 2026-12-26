# The engine's library, for the modules: `qjs` of this repository, or `quickjs` of a project that builds the engine itself. Set
# QJS_ENGINE_TARGET for another name.
if(NOT QJS_ENGINE_TARGET)
  if(TARGET qjs)
    set(QJS_ENGINE_TARGET qjs)
  elseif(TARGET quickjs)
    set(QJS_ENGINE_TARGET quickjs)
  else()
    message(FATAL_ERROR "The modules of the engine need its library: add the engine first, or set QJS_ENGINE_TARGET")
  endif()
endif()
