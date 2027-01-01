# Writes a compiled shader as a C array, aligned as the graphics chip wants.
file(READ ${BINARY} hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(WRITE ${NAME}.h "static const unsigned char ${NAME}[] __attribute__((aligned(64))) = {${bytes}};\n")
