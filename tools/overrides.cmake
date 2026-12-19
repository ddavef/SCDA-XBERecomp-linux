# The guest functions an executable overrides (its exported sub_XXXXXXXX), as the --dynamic-list its game code links
# with on Linux: the game code's calls to those bind to the executable, every other call to the body beside it.
# cmake -DNM=<nm> -DEXE=<executable> -DOUT=<list> -P overrides.cmake
execute_process(COMMAND ${NM} -D --defined-only ${EXE} OUTPUT_VARIABLE symbols COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "[TW] sub_[0-9A-F]+" found "${symbols}")
set(list "{\n")
foreach(entry ${found})
    string(REGEX REPLACE "^[TW] " "" name "${entry}")
    string(APPEND list "    ${name};\n")
endforeach()
string(APPEND list "};\n")
# rewritten only when it changes, so the game code relinks only then
file(WRITE ${OUT}.new "${list}")
file(COPY_FILE ${OUT}.new ${OUT} ONLY_IF_DIFFERENT)
file(REMOVE ${OUT}.new)
