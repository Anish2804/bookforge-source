add_executable(bookforge module.cpp)
target_link_libraries(bookforge PRIVATE bf_portable_session)
set_target_properties(bookforge PROPERTIES SUFFIX ".mjs")
target_link_options(bookforge PRIVATE
    --no-entry -sEXPORTED_FUNCTIONS=_free -sMODULARIZE -sEXPORT_ES6 -sENVIRONMENT=worker,node
    -sDYNAMIC_EXECUTION=0  # works under a content security policy without unsafe-eval
    -sEXPORTED_RUNTIME_METHODS=FS,HEAPU8,stringToNewUTF8)

# The worker and page modules import the compiled one by relative path, so they are served together.
foreach(module archive runtime worker client)
    configure_file(${module}.mjs ${module}.mjs COPYONLY)
endforeach()
