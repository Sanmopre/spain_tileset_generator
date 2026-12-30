# Puts text files into the program: cmake -DOUT=x.cpp -DFILES="name=path|name=path" -P embed.cmake
# writes `namespace st::embedded { extern const std::string_view name; }`. As bytes: MSVC refuses long string literals.
set(code "// made by embed.cmake\n#include <string_view>\nnamespace st::embedded {\n")
string(REPLACE "|" ";" FILES "${FILES}")
foreach(item IN LISTS FILES)
  string(REGEX MATCH "^([^=]+)=(.*)$" _ "${item}")
  set(name "${CMAKE_MATCH_1}")
  file(READ "${CMAKE_MATCH_2}" hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "char(0x\\1)," bytes "${hex}")
  string(REGEX REPLACE "((char\\(0x..\\),)(char\\(0x..\\),)(char\\(0x..\\),)(char\\(0x..\\),)(char\\(0x..\\),)(char\\(0x..\\),)(char\\(0x..\\),)(char\\(0x..\\),))" "\\1\n" bytes "${bytes}")
  string(APPEND code "static const char ${name}_[] = {${bytes}0};\nextern const std::string_view ${name};\nconst std::string_view ${name}{${name}_, sizeof ${name}_ - 1};\n")
endforeach()
file(WRITE "${OUT}" "${code}}\n")
