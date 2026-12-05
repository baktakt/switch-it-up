# Turns binary files into C++ arrays so they can be linked into the program.
# The app has no asset files to find at run time, which keeps boot simple on
# every platform.
#
#   siu_embed_binary(<target> <file> <symbol> [<file> <symbol> ...])
#
# creates a library <target> that defines, for every pair:
#
#   extern const unsigned char <symbol>[];
#   extern const std::size_t <symbol>_size;

if(CMAKE_SCRIPT_MODE_FILE AND DEFINED EMBED_INPUT)
    # Script mode: called at build time to write one source file.
    file(READ "${EMBED_INPUT}" hex HEX)
    string(LENGTH "${hex}" hexLength)
    math(EXPR size "${hexLength} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],))" "\\1\n" bytes "${bytes}")
    get_filename_component(name "${EMBED_INPUT}" NAME)
    file(WRITE "${EMBED_OUTPUT}"
        "// Generated from ${name} by cmake/EmbedBinary.cmake. Do not edit.\n"
        "#include <cstddef>\n\n"
        "extern const unsigned char ${EMBED_SYMBOL}[];\n"
        "extern const std::size_t ${EMBED_SYMBOL}_size;\n\n"
        "const unsigned char ${EMBED_SYMBOL}[] = {\n${bytes}\n};\n"
        "const std::size_t ${EMBED_SYMBOL}_size = ${size};\n")
    return()
endif()

set(SIU_EMBED_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(siu_embed_binary target)
    set(arguments ${ARGN})
    set(sources "")
    while(arguments)
        list(POP_FRONT arguments input symbol)
        get_filename_component(input "${input}" ABSOLUTE)
        set(output "${CMAKE_CURRENT_BINARY_DIR}/embedded/${symbol}.cpp")
        add_custom_command(
            OUTPUT "${output}"
            COMMAND ${CMAKE_COMMAND}
                "-DEMBED_INPUT=${input}" "-DEMBED_OUTPUT=${output}" "-DEMBED_SYMBOL=${symbol}"
                -P "${SIU_EMBED_SCRIPT}"
            DEPENDS "${input}" "${SIU_EMBED_SCRIPT}"
            COMMENT "Embedding ${symbol}"
            VERBATIM
        )
        list(APPEND sources "${output}")
    endwhile()
    add_library(${target} STATIC ${sources})
endfunction()
